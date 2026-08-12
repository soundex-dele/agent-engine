#ifndef AGENT_ENGINE_LLM_LLM_PROVIDER_H
#define AGENT_ENGINE_LLM_LLM_PROVIDER_H

#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <cstdint>
#include <map>
#include <agent_engine/core/types.h>

namespace agent_engine {

/**
 * @brief Abstract base class for LLM providers
 *
 * Defines the interface that all LLM providers must implement.
 * Supports both sync and streaming chat completions.
 */
class LLMProvider {
public:
    struct RequestContext {
        std::uint64_t request_id = 0;
        std::function<bool()> is_cancelled;

        bool isCancellationRequested() const {
            return is_cancelled && is_cancelled();
        }
    };
    /**
     * @brief Configuration for LLM provider
     */
    struct Config {
        std::string api_key;
        std::string base_url;
        std::string model;
        int max_tokens = 4096;
        double temperature = 0.7;
        int timeout_seconds = 120;
        std::map<std::string, std::string> extra_headers;

        // Enable response caching
        bool enable_cache = true;

        // For Anthropic-specific configs
        std::string api_version = "2023-06-01";
    };

    /**
     * @brief Response from LLM provider
     */
    struct Response {
        std::string content;
        std::string thinking;        // Thinking/reasoning content (separate from text)
        std::string model;
        std::string finish_reason;
        TokenUsage token_usage;
        bool success = true;
        std::string error_message;

        // Tool calls in the response
        std::vector<ToolCall> tool_calls;
    };

    /**
     * @brief Streaming chunk from LLM provider
     */
    struct StreamChunk {
        std::string content;
        std::string model;
        bool is_done = false;
        std::string finish_reason;
        TokenUsage token_usage;
        bool success = true;
        std::string error_message;
    };

    /**
     * @brief Stream callback type
     */
    using StreamCallback = std::function<void(const StreamChunk&)>;

    virtual ~LLMProvider() = default;

    /**
     * @brief Send chat completion request (non-streaming)
     * @param messages Conversation messages
     * @param system Optional system prompt (string or SystemPromptBlock array)
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    virtual Response chat(
        const std::vector<Message>& messages,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) = 0;

    virtual Response chatWithContext(
        const std::vector<Message>& messages,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context
    ) {
        if (context.isCancellationRequested()) {
            Response response;
            response.success = false;
            response.error_message = "request cancelled";
            return response;
        }
        auto response = chat(messages, system, tools);
        if (context.isCancellationRequested()) {
            response.success = false;
            response.content.clear();
            response.tool_calls.clear();
            response.error_message = "request cancelled";
        }
        return response;
    }

    /**
     * @brief Send chat completion request with system blocks (for cache control)
     * @param messages Conversation messages
     * @param system_blocks System prompt blocks with cache control
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    virtual Response chatWithSystemBlocks(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    ) {
        // Default implementation: concatenate blocks without cache control
        std::string combined;
        for (const auto& block : systemBlocks) {
            if (!combined.empty()) combined += "\n\n";
            combined += block.text;
        }
        return chat(messages, combined, tools);
    }

    virtual Response chatWithSystemBlocksAndContext(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context
    ) {
        std::string combined;
        for (const auto& block : systemBlocks) {
            if (!combined.empty()) combined += "\n\n";
            combined += block.text;
        }
        return chatWithContext(messages, combined, tools, context);
    }

    /**
     * @brief Send chat completion request (streaming)
     * @param messages Conversation messages
     * @param callback Callback for each chunk
     * @param system Optional system prompt
     * @param tools Optional tool definitions
     * @return Final Response after streaming completes
     */
    virtual Response chatStream(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) = 0;

    virtual Response chatStreamWithContext(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context
    ) {
        if (context.isCancellationRequested()) {
            Response response;
            response.success = false;
            response.error_message = "request cancelled";
            return response;
        }
        return chatStream(
            messages,
            [callback, context](const StreamChunk& chunk) {
                if (callback && !context.isCancellationRequested()) {
                    callback(chunk);
                }
            },
            system, tools);
    }

    /**
     * @brief Send streaming request with system blocks (for cache control)
     * @param messages Conversation messages
     * @param callback Callback for each chunk
     * @param system_blocks System prompt blocks with cache control
     * @param tools Optional tool definitions
     * @return Final Response after streaming completes
     */
    virtual Response chatStreamWithSystemBlocks(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    ) {
        // Default implementation: concatenate blocks without cache control
        std::string combined;
        for (const auto& block : systemBlocks) {
            if (!combined.empty()) combined += "\n\n";
            combined += block.text;
        }
        return chatStream(messages, callback, combined, tools);
    }

    virtual Response chatStreamWithSystemBlocksAndContext(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools,
        const RequestContext& context
    ) {
        std::string combined;
        for (const auto& block : systemBlocks) {
            if (!combined.empty()) combined += "\n\n";
            combined += block.text;
        }
        return chatStreamWithContext(
            messages, std::move(callback), combined, tools, context);
    }

    /**
     * @brief Get provider name
     */
    virtual std::string getName() const = 0;

    /**
     * @brief Get default model for this provider
     */
    virtual std::string getDefaultModel() const = 0;

    /**
     * @brief Health check for the provider
     * @return true if provider is healthy and can make requests
     */
    virtual bool healthCheck() = 0;

    /**
     * @brief Update provider configuration
     */
    virtual void updateConfig(const Config& config) {
        m_config = config;
    }

    /**
     * @brief Get current configuration
     */
    const Config& getConfig() const {
        return m_config;
    }

protected:
    Config m_config;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_LLM_LLM_PROVIDER_H
