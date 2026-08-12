#ifndef AGENT_ENGINE_LLM_PROVIDERS_OPENAI_LLM_PROVIDER_H
#define AGENT_ENGINE_LLM_PROVIDERS_OPENAI_LLM_PROVIDER_H

#include <memory>
#include <string>

#include <agent_engine/llm/llm_provider.h>
#include <agent_engine/protocol/http_client.h>  // IHttpClient, IRetrySleeper, StdRetrySleeper, CurlHttpClient
#include <agent_engine/agent_config.h>

namespace agent_engine {

// ============================================================================
// OpenAILlmProvider
// ============================================================================
//
// LLMProvider implementation that talks to the OpenAI Chat Completions endpoint
// (https://api.openai.com/v1/chat/completions) over an injectable IHttpClient
// (production: CurlHttpClient) with retry/backoff. Replaces the former
// OpenAIChatTransport (IChatCompletionTransport) + OpenAILlmProviderAdapter
// pair: the HTTP+retry logic and the ChatCompletionResponse ->
// LLMProvider::Response mapping are merged into this single class.
//
// chatStream() uses the Chat Completions SSE protocol and forwards text deltas
// as they arrive while accumulating tool calls and usage into the final result.
//
// The API key is provided at construction time (the caller reads
// OPENAI_API_KEY); an empty key is rejected with ErrorCode::MissingApiKey. The
// Authorization value is never exposed through logs, errors, or exceptions.
class OpenAILlmProvider : public LLMProvider {
public:
    // Full constructor: caller supplies the HTTP client and owns the sleeper
    // (passed by reference). Used by tests with injected fakes.
    OpenAILlmProvider(LLMProvider::Config config,
                      std::shared_ptr<IHttpClient> http,
                      IRetrySleeper& sleeper);

    // Convenience constructor for production: creates a default CurlHttpClient
    // and a default StdRetrySleeper owned by this provider.
    explicit OpenAILlmProvider(LLMProvider::Config config);

    ~OpenAILlmProvider() override = default;

    Response chat(const std::vector<Message>& messages,
                  const std::string& system = "",
                  const std::vector<ToolDefinition>& tools = {}) override;
    Response chatWithContext(
        const std::vector<Message>& messages,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    Response chatStream(const std::vector<Message>& messages,
                        StreamCallback callback,
                        const std::string& system = "",
                        const std::vector<ToolDefinition>& tools = {}) override;
    Response chatStreamWithContext(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    std::string getName() const override { return "openai"; }
    std::string getDefaultModel() const override { return m_config.model; }
    bool healthCheck() override { return m_http != nullptr; }

private:
    // Build a ChatCompletionRequest, POST it via m_http with retry, and map the
    // ChatCompletionResponse -> LLMProvider::Response.
    Response completeAndMap(const std::vector<Message>& messages,
                            const std::string& system,
                            const std::vector<ToolDefinition>& tools,
                            const RequestContext& context);
    Response streamAndMap(const std::vector<Message>& messages,
                          StreamCallback callback,
                          const std::string& system,
                          const std::vector<ToolDefinition>& tools,
                          const RequestContext& context);

    static bool isRetryableStatus(int status);
    static std::chrono::milliseconds retryDelay(const HttpResponse& response,
                                                 int attempt);
    static AgentError decodeOpenAIError(const HttpResponse& response);

    // Resolve the chat completions endpoint URL from the configured base_url
    // (defaulting to the public OpenAI base when empty), stripping any trailing
    // slash and appending "/chat/completions".
    std::string endpointUrl() const;

    std::string m_apiKey;
    int m_timeoutMs = 60000;
    int m_maxRetries = 2;
    std::shared_ptr<IHttpClient> m_http;
    IRetrySleeper& m_sleeper;
    StdRetrySleeper m_defaultSleeper;

    // Default API base when config.base_url is empty. endpointUrl() appends
    // "/chat/completions" to produce the full endpoint.
    static constexpr const char* kOpenAIDefaultBaseUrl =
        "https://api.openai.com/v1";
};

}  // namespace agent_engine

#endif  // AGENT_ENGINE_LLM_PROVIDERS_OPENAI_LLM_PROVIDER_H
