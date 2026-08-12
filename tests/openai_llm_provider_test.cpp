// tests/agent_engine/openai_llm_provider_test.cpp
//
// Unit test for OpenAILlmProvider with a mock IHttpClient (no network, no API
// key). Validates the HTTP request shape, retry behavior on non-200, the
// ChatCompletionResponse -> LLMProvider::Response mapping, and synthetic
// chatStream.
#include <atomic>
#include <chrono>
#include <memory>
#include <string>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "agent_engine/llm/providers/openai_llm_provider.h"
#include "agent_engine/protocol/http_client.h"   // IHttpClient, HttpRequest, HttpResponse, IRetrySleeper
#include "agent_engine/protocol/result.h"        // Result

namespace {

// A no-op sleeper so retry tests don't actually sleep.
class NoopSleeper : public agent_engine::IRetrySleeper {
public:
    void sleepFor(std::chrono::milliseconds) override {}
    std::atomic<int> calls{0};
};

// A configurable mock IHttpClient. It records the last HttpRequest and returns
// a scripted HttpResponse (status/body). post() never fails at the transport
// level — it always returns a successful Result carrying the scripted response,
// so the test controls behavior purely via the status code and body.
class MockHttpClient : public agent_engine::IHttpClient {
public:
    agent_engine::Result<agent_engine::HttpResponse> post(
        const agent_engine::HttpRequest& request) override {
        lastUrl = request.url;
        lastBody = request.body;
        lastHeaders = request.headers;
        for (const auto& [k, v] : request.headers) {
            (void)k; (void)v;
        }
        postCount++;
        agent_engine::HttpResponse resp;
        resp.status = nextStatus;
        resp.body = nextBody;
        return agent_engine::Result<agent_engine::HttpResponse>::success(resp);
    }

    // Script the next response.
    void setNext(int status, const std::string& body) {
        nextStatus = status;
        nextBody = body;
    }

    int postCount = 0;
    std::string lastUrl;
    std::string lastBody;
    std::map<std::string, std::string> lastHeaders;

private:
    int nextStatus = 200;
    std::string nextBody;
};

class StreamingMockHttpClient : public MockHttpClient {
public:
    agent_engine::Result<agent_engine::HttpResponse> postStream(
        const agent_engine::HttpRequest& request,
        StreamCallback callback) override {
        lastStreamBody = request.body;
        for (const auto& part : parts) {
            if (!callback(part)) {
                return agent_engine::Result<agent_engine::HttpResponse>::failure(
                    agent_engine::AgentError(agent_engine::ErrorCode::Cancelled,
                                             "stream aborted", false));
            }
        }
        agent_engine::HttpResponse response;
        response.status = status;
        return agent_engine::Result<agent_engine::HttpResponse>::success(
            std::move(response));
    }

    int status = 200;
    std::vector<std::string> parts;
    std::string lastStreamBody;
};

// Build a minimal valid OpenAI Chat Completions 200 response body.
std::string makeOkBody(const std::string& content,
                       int prompt = 10, int completion = 5) {
    nlohmann::json body = nlohmann::json::object();
    body["choices"] = nlohmann::json::array({
        nlohmann::json::object({
            {"message", nlohmann::json::object({
                {"role", "assistant"},
                {"content", content},
            })},
            {"finish_reason", "stop"},
        }),
    });
    body["usage"] = nlohmann::json::object({
        {"prompt_tokens", prompt},
        {"completion_tokens", completion},
        {"total_tokens", prompt + completion},
    });
    return body.dump();
}

agent_engine::LLMProvider::Config makeConfig() {
    agent_engine::LLMProvider::Config cfg;
    cfg.api_key = "sk-test-key";
    cfg.model = "gpt-4.1";
    cfg.max_tokens = 128;
    cfg.timeout_seconds = 60;
    return cfg;
}

}  // namespace

// A 200 response maps content, model, finish_reason, and usage correctly.
TEST(OpenAILlmProviderTest, ChatMaps200Response) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);

    http->setNext(200, makeOkBody("hello there"));
    auto resp = provider.chat({}, "be helpful");

    EXPECT_TRUE(resp.success);
    EXPECT_EQ(resp.content, "hello there");
    EXPECT_EQ(resp.model, "gpt-4.1");
    EXPECT_EQ(resp.finish_reason, "stop");
    EXPECT_EQ(resp.token_usage.total_tokens, 15);
    EXPECT_EQ(resp.token_usage.prompt_tokens, 10);
    EXPECT_EQ(resp.token_usage.completion_tokens, 5);
    EXPECT_TRUE(resp.tool_calls.empty());
    ASSERT_EQ(http->postCount, 1);
}

// The Authorization header carries the bearer key and is never empty.
TEST(OpenAILlmProviderTest, AuthorizationHeaderSet) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);

    http->setNext(200, makeOkBody("ok"));
    provider.chat({});

    EXPECT_EQ(http->lastHeaders.at("Authorization"), "Bearer sk-test-key");
    EXPECT_EQ(http->lastHeaders.at("Content-Type"), "application/json");
}

// The request body is valid OpenAI chat-completions JSON carrying the model.
TEST(OpenAILlmProviderTest, RequestBodyCarriesModel) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);

    http->setNext(200, makeOkBody("ok"));
    provider.chat({});

    auto body = nlohmann::json::parse(http->lastBody);
    EXPECT_EQ(body["model"], "gpt-4.1");
    EXPECT_EQ(body["max_completion_tokens"], 128);
}

// A non-200 status that is NOT retryable (400) returns a failed Response
// without retrying (single post).
TEST(OpenAILlmProviderTest, NonRetryableStatusNoRetry) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);

    http->setNext(400, R"({"error":{"message":"bad request"}})");
    auto resp = provider.chat({});

    EXPECT_FALSE(resp.success);
    EXPECT_NE(resp.error_message.find("bad request"), std::string::npos);
    EXPECT_EQ(http->postCount, 1);  // 400 is not retryable
}

// chatStream synthesizes a content chunk then a done chunk from the full chat().
TEST(OpenAILlmProviderTest, ChatStreamEmitsTwoChunks) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);

    http->setNext(200, makeOkBody("streamed content"));

    int chunkCount = 0;
    std::string lastContent;
    bool sawDone = false;
    auto resp = provider.chatStream({}, [&](const agent_engine::LLMProvider::StreamChunk& c) {
        ++chunkCount;
        if (!c.is_done) {
            lastContent = c.content;
        } else {
            sawDone = true;
        }
    });

    EXPECT_EQ(chunkCount, 2);
    EXPECT_EQ(lastContent, "streamed content");
    EXPECT_TRUE(sawDone);
    EXPECT_TRUE(resp.success);
    EXPECT_EQ(resp.content, "streamed content");
}

TEST(OpenAILlmProviderTest, NativeStreamEmitsIncrementalContentAndUsage) {
    auto http = std::make_shared<StreamingMockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(
        makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);
    http->parts = {
        "data: {\"model\":\"gpt-4.1\",\"choices\":[{\"delta\":{\"content\":\"Hel\"},\"finish_reason\":null}]}\n\n",
        "data: {\"choices\":[{\"delta\":{\"content\":\"lo\"},\"finish_reason\":\"stop\"}]}\n\n",
        "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2,\"total_tokens\":5}}\n\n",
        "data: [DONE]\n\n"};

    std::vector<std::string> deltas;
    bool done = false;
    auto response = provider.chatStream({}, [&](const auto& chunk) {
        if (chunk.is_done) done = true;
        else if (!chunk.content.empty()) deltas.push_back(chunk.content);
    });

    ASSERT_TRUE(response.success);
    EXPECT_EQ(deltas, (std::vector<std::string>{"Hel", "lo"}));
    EXPECT_EQ(response.content, "Hello");
    EXPECT_EQ(response.finish_reason, "stop");
    EXPECT_EQ(response.token_usage.total_tokens, 5);
    EXPECT_TRUE(done);
    EXPECT_TRUE(nlohmann::json::parse(http->lastStreamBody)["stream"]);
}

TEST(OpenAILlmProviderTest, NativeStreamAccumulatesToolArguments) {
    auto http = std::make_shared<StreamingMockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(
        makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);
    http->parts = {
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_1\",\"function\":{\"name\":\"weather\",\"arguments\":\"{\\\"city\\\":\"}}]},\"finish_reason\":null}]}\n\n",
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":{\"arguments\":\"\\\"Shanghai\\\"}\"}}]},\"finish_reason\":\"tool_calls\"}]}\n\n",
        "data: [DONE]\n\n"};

    auto response = provider.chatStream({}, [](const auto&) {});
    ASSERT_TRUE(response.success);
    ASSERT_EQ(response.tool_calls.size(), 1u);
    EXPECT_EQ(response.tool_calls[0].tool_name, "weather");
    EXPECT_EQ(response.tool_calls[0].tool_call_id, "call_1");
    EXPECT_EQ(response.tool_calls[0].tool_input, R"({"city":"Shanghai"})");
}

TEST(OpenAILlmProviderTest, CancelledContextSkipsHttpRequest) {
    auto http = std::make_shared<MockHttpClient>();
    NoopSleeper sleeper;
    agent_engine::OpenAILlmProvider provider(
        makeConfig(), std::shared_ptr<agent_engine::IHttpClient>(http), sleeper);
    agent_engine::LLMProvider::RequestContext context;
    context.request_id = 7;
    context.is_cancelled = [] { return true; };

    auto response = provider.chatWithContext({}, "", {}, context);

    EXPECT_FALSE(response.success);
    EXPECT_NE(response.error_message.find("cancelled"), std::string::npos);
    EXPECT_EQ(http->postCount, 0);
}
