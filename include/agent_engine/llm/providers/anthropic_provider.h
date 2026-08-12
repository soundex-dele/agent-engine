#ifndef AGENT_ENGINE_LLM_PROVIDERS_ANTHROPIC_PROVIDER_H
#define AGENT_ENGINE_LLM_PROVIDERS_ANTHROPIC_PROVIDER_H

#include <agent_engine/llm/llm_provider.h>
#include <agent_engine/llm/sse_parser.h>
#include <agent_engine/protocol/http_client.h>  // IHttpClient
#include <agent_engine/protocol/curl_http_client.h>  // CurlHttpClient
#include <memory>
#include <mutex>
#include <string>

namespace agent_engine {

/**
 * @brief SSE 流式传输上下文
 */
struct SSEStreamingContext {
    SSEParser parser;
    LLMProvider::StreamCallback user_callback;
    std::string accumulated_content;
    std::vector<ToolCall> accumulated_tool_calls;
    std::string current_stop_reason;
    TokenUsage token_usage;
    bool has_error = false;
    std::string error_message;
    std::mutex mutex;
};

/**
 * @brief Anthropic Claude API provider
 *
 * Implements LLM provider interface for Anthropic's Claude API.
 * Uses libcurl for HTTP requests.
 *
 * Thread-safe: All public methods are thread-safe.
 */
class AnthropicProvider : public LLMProvider {
public:
    /**
     * @brief Constructor
     * @param config Provider configuration
     * @param http Optional injectable IHttpClient (defaults to CurlHttpClient).
     *            Tests pass a fake; production uses the default.
     */
    explicit AnthropicProvider(const Config& config,
                               std::shared_ptr<IHttpClient> http = nullptr);

    /**
     * @brief Destructor
     */
    ~AnthropicProvider() override;

    /**
     * @brief Send chat completion request (non-streaming)
     */
    Response chat(
        const std::vector<Message>& messages,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) override;
    Response chatWithContext(
        const std::vector<Message>& messages,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    /**
     * @brief Send chat completion request with system blocks
     */
    Response chatWithSystemBlocks(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    ) override;
    Response chatWithSystemBlocksAndContext(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    /**
     * @brief Send chat completion request (streaming)
     */
    Response chatStream(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) override;
    Response chatStreamWithContext(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    /**
     * @brief Send streaming request with system blocks
     */
    Response chatStreamWithSystemBlocks(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    ) override;
    Response chatStreamWithSystemBlocksAndContext(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context) override;

    /**
     * @brief Get provider name
     */
    std::string getName() const override {
        return "anthropic";
    }

    /**
     * @brief Get default model
     */
    std::string getDefaultModel() const override {
        return "claude-sonnet-4-20250514";
    }

    /**
     * @brief Health check
     */
    bool healthCheck() override;

    /**
     * @brief Update provider configuration (thread-safe override)
     */
    void updateConfig(const Config& config) override;

private:
    mutable std::mutex m_mutex;
    Config m_config;  // Store configuration
    std::shared_ptr<IHttpClient> m_http;  // HTTP transport (CurlHttpClient or injected fake)

    /**
     * @brief Build API request body (legacy string system)
     */
    std::string buildRequestBody(
        const std::vector<Message>& messages,
        const std::string& system,
        const std::vector<ToolDefinition>& tools
    );

    /**
     * @brief Build API request body with system blocks
     */
    std::string buildRequestBodyWithSystemBlocks(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools
    );

    /**
     * @brief Build system blocks array for API request
     * Following Claude Code's buildSystemPromptBlocks pattern
     */
    nlohmann::json buildSystemBlocksArray(
        const std::vector<SystemPromptBlock>& systemBlocks,
        bool enable_prompt_caching = true
    );

    /**
     * @brief Add cache breakpoints to messages
     * Following Claude Code's addCacheBreakpoints pattern
     */
    nlohmann::json addCacheBreakpointsToMessages(
        const std::vector<Message>& messages,
        bool enable_prompt_caching = true,
        bool skip_cache_write = false
    );

    /**
     * @brief Parse API response
     */
    Response parseResponse(const std::string& responseBody);

    /**
     * @brief Make HTTP POST request
     */
    struct HttpResponse {
        long status_code = 0;
        std::string body;
        std::string error_message;
        bool success = false;
    };

    HttpResponse makeHttpRequest(const std::string& url, const std::string& jsonBody);

    /**
     * @brief Make HTTP POST request with SSE streaming
     */
    HttpResponse makeHttpRequestStream(
        const std::string& url,
        const std::string& jsonBody,
        std::shared_ptr<SSEStreamingContext> streaming_ctx
    );

    /**
     * @brief Convert messages to Anthropic format
     */
    nlohmann::json convertMessagesToAnthropicFormat(
        const std::vector<Message>& messages,
        const std::string& system
    );
};

} // namespace agent_engine

#endif // AGENT_ENGINE_LLM_PROVIDERS_ANTHROPIC_PROVIDER_H
