// Integration test for AnthropicProvider streaming (B2).
//
// AnthropicProvider::chatStream parses the full SSE body via SSEParser and
// fires the user callback per content_block_delta. Before the SSEParser fix the
// callback never fired and chatStream returned empty content. Here a mock
// IHttpClient returns a canned Anthropic SSE body and we assert the callback
// receives accumulated content deltas and the final Response carries the full
// text — proving the streaming path is unblocked end to end.

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/core/types.h"
#include "agent_engine/llm/llm_provider.h"
#include "agent_engine/llm/providers/anthropic_provider.h"
#include "agent_engine/protocol/http_client.h"  // IHttpClient, HttpRequest, HttpResponse
#include "agent_engine/protocol/result.h"       // Result

namespace {

class MockHttpClient : public agent_engine::IHttpClient {
public:
    agent_engine::Result<agent_engine::HttpResponse> post(
        const agent_engine::HttpRequest& /*request*/) override {
        ++postCount;
        agent_engine::HttpResponse resp;
        resp.status = nextStatus;
        resp.body = nextBody;
        return agent_engine::Result<agent_engine::HttpResponse>::success(resp);
    }

    void setNext(int status, const std::string& body) {
        nextStatus = status;
        nextBody = body;
    }

    int postCount = 0;

private:
    int nextStatus = 200;
    std::string nextBody;
};

agent_engine::LLMProvider::Config makeConfig() {
    agent_engine::LLMProvider::Config cfg;
    cfg.api_key = "sk-test-key";
    cfg.model = "claude-test";
    cfg.max_tokens = 128;
    cfg.timeout_seconds = 60;
    return cfg;
}

// A minimal Anthropic stream: a single text block ("Hello, world") split across
// two text deltas, then usage/stop. Properly framed with blank-line boundaries.
const char* kStreamBody =
    R"SSE(event: message_start
data: {"type":"message_start","message":{"id":"msg_1","type":"message","role":"assistant","model":"claude-test","content":[],"stop_reason":null,"usage":{"input_tokens":10,"output_tokens":0}}}

event: content_block_start
data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}

event: content_block_delta
data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Hello"}}

event: content_block_delta
data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":", world"}}

event: content_block_stop
data: {"type":"content_block_stop","index":0}

event: message_delta
data: {"type":"message_delta","delta":{"stop_reason":"end_turn"},"usage":{"output_tokens":7}}

event: message_stop
data: {"type":"message_stop"}

)SSE";

TEST(AnthropicStreamingTest, StreamCallbackReceivesAccumulatedContent) {
    auto http = std::make_shared<MockHttpClient>();
    agent_engine::AnthropicProvider provider(makeConfig(), http);

    http->setNext(200, kStreamBody);

    std::vector<std::string> deltas;
    bool sawDone = false;
    std::string doneContent;
    auto resp = provider.chatStream(
        {agent_engine::Message(agent_engine::MessageRole::USER, "hi")},
        [&](const agent_engine::LLMProvider::StreamChunk& chunk) {
            if (chunk.is_done) {
                sawDone = true;
                doneContent = chunk.content;
            } else {
                deltas.push_back(chunk.content);
            }
        });

    // Before the fix the content_block_delta callback never fired, so `deltas`
    // was empty and resp.content was empty.
    ASSERT_EQ(deltas.size(), 2u);
    EXPECT_EQ(deltas[0], "Hello");
    EXPECT_EQ(deltas[1], "Hello, world");

    EXPECT_TRUE(sawDone);
    EXPECT_EQ(doneContent, "Hello, world");

    EXPECT_TRUE(resp.success);
    EXPECT_EQ(resp.content, "Hello, world");
    EXPECT_EQ(resp.finish_reason, "end_turn");
    EXPECT_EQ(http->postCount, 1);
}

TEST(AnthropicStreamingTest, StreamErrorBodySurfacesFailure) {
    // A stream carrying an Anthropic error event must surface as a failed
    // Response rather than silently empty content.
    auto http = std::make_shared<MockHttpClient>();
    agent_engine::AnthropicProvider provider(makeConfig(), http);

    const char* errBody =
        R"SSE(event: error
data: {"type":"error","error":{"type":"overloaded_error","message":"Overloaded"}}

)SSE";
    http->setNext(200, errBody);

    auto resp = provider.chatStream(
        {agent_engine::Message(agent_engine::MessageRole::USER, "hi")},
        [](const agent_engine::LLMProvider::StreamChunk&) {});

    // Before the fix the error event's callback never fired, so has_error stayed
    // false and chatStream returned success with empty content. After the fix the
    // error event is dispatched and surfaces as a failed response.
    EXPECT_FALSE(resp.success);
    EXPECT_FALSE(resp.error_message.empty());
}

}  // namespace
