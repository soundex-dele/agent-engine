#ifndef AGENT_ENGINE_LLM_LLM_MANAGER_H
#define AGENT_ENGINE_LLM_LLM_MANAGER_H

#include <string>
#include <vector>
#include <memory>
#include <map>
#include <mutex>
#include <functional>
#include <agent_engine/llm/llm_provider.h>
#include <agent_engine/core/types.h>

namespace agent_engine {

/**
 * @brief Manager for LLM providers
 *
 * Handles registration, retrieval, and usage of multiple LLM providers.
 * Thread-safe for concurrent access.
 */
class LLMManager {
public:
    /**
     * @brief Stream callback type (delegates to provider's callback)
     */
    using StreamCallback = LLMProvider::StreamCallback;

    /**
     * @brief Constructor
     */
    LLMManager();

    /**
     * @brief Destructor
     */
    ~LLMManager();

    /**
     * @brief Register an LLM provider
     * @param name Provider name (e.g., "anthropic", "openai")
     * @param provider Provider instance
     */
    void registerProvider(const std::string& name, std::unique_ptr<LLMProvider> provider);

    /**
     * @brief Unregister an LLM provider
     * @param name Provider name
     */
    void unregisterProvider(const std::string& name);

    /**
     * @brief Get a registered provider
     * @param name Provider name
     * @return Provider pointer or nullptr if not found
     */
    LLMProvider* getProvider(const std::string& name);

    /**
     * @brief Get the default provider
     * @return Default provider pointer
     */
    LLMProvider* getDefaultProvider();

    /**
     * @brief Set the default provider
     * @param name Provider name
     * @return true if successful, false if provider not found
     */
    bool setDefaultProvider(const std::string& name);

    /**
     * @brief Get list of registered provider names
     */
    std::vector<std::string> getRegisteredProviders() const;

    /**
     * @brief Send chat request using default provider
     * @param messages Conversation messages
     * @param system Optional system prompt
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    LLMProvider::Response chat(
        const std::vector<Message>& messages,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Send chat request using specific provider
     * @param providerName Provider name
     * @param messages Conversation messages
     * @param system Optional system prompt
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    LLMProvider::Response chat(
        const std::string& providerName,
        const std::vector<Message>& messages,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Send streaming chat request using default provider
     * @param messages Conversation messages
     * @param callback Stream callback
     * @param system Optional system prompt
     * @param tools Optional tool definitions
     * @return Final response after streaming completes
     */
    LLMProvider::Response chatStream(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Send streaming chat request using specific provider
     * @param providerName Provider name
     * @param messages Conversation messages
     * @param callback Stream callback
     * @param system Optional system prompt
     * @param tools Optional tool definitions
     * @return Final response after streaming completes
     */
    LLMProvider::Response chatStream(
        const std::string& providerName,
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Send chat request with system blocks (default provider)
     * Following Claude Code's system prompt caching pattern
     * @param messages Conversation messages
     * @param system_blocks System prompt blocks with cache control
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    LLMProvider::Response chatWithSystemBlocks(
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Send chat request with system blocks (specific provider)
     * @param providerName Provider name
     * @param messages Conversation messages
     * @param system_blocks System prompt blocks with cache control
     * @param tools Optional tool definitions
     * @return Response from LLM
     */
    LLMProvider::Response chatWithSystemBlocks(
        const std::string& providerName,
        const std::vector<Message>& messages,
        const std::vector<SystemPromptBlock>& systemBlocks,
        const std::vector<ToolDefinition>& tools = {}
    );

    /**
     * @brief Health check for all providers
     * @return Map of provider name to health status
     */
    std::map<std::string, bool> healthCheckAll();

    /**
     * @brief Health check for specific provider
     * @param name Provider name
     * @return true if healthy, false otherwise
     */
    bool healthCheck(const std::string& name);

private:
    mutable std::mutex m_mutex;
    std::map<std::string, std::unique_ptr<LLMProvider>> m_providers;
    std::string m_defaultProvider;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_LLM_LLM_MANAGER_H
