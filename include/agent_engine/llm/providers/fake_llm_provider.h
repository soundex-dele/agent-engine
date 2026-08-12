#ifndef AGENT_ENGINE_LLM_PROVIDERS_FAKE_LLM_PROVIDER_H
#define AGENT_ENGINE_LLM_PROVIDERS_FAKE_LLM_PROVIDER_H

#include <agent_engine/llm/llm_provider.h>
#include <queue>
#include <mutex>

namespace agent_engine {

/**
 * @brief Fake LLM provider for testing
 *
 * Provides pre-configured responses without making actual API calls.
 * Useful for testing agent workflows without API costs.
 */
class FakeLLMProvider : public LLMProvider {
public:
    /**
     * @brief Constructor with default multi-step ReAct responses
     */
    FakeLLMProvider();

    /**
     * @brief Constructor with custom response queue
     * @param responses Queue of responses to return
     */
    explicit FakeLLMProvider(const std::queue<Response>& responses);

    /**
     * @brief Destructor
     */
    ~FakeLLMProvider() override = default;

    /**
     * @brief Send chat completion request (non-streaming)
     */
    Response chat(
        const std::vector<Message>& messages,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) override;

    /**
     * @brief Send chat completion request (streaming)
     */
    Response chatStream(
        const std::vector<Message>& messages,
        StreamCallback callback,
        const std::string& system = "",
        const std::vector<ToolDefinition>& tools = {}
    ) override;

    /**
     * @brief Get provider name
     */
    std::string getName() const override {
        return "fake";
    }

    /**
     * @brief Get default model
     */
    std::string getDefaultModel() const override {
        return "fake-model";
    }

    /**
     * @brief Health check - always returns true
     */
    bool healthCheck() override {
        return true;
    }

    /**
     * @brief Add a response to the queue
     * @param response Response to add
     */
    void addResponse(const Response& response);

    /**
     * @brief Add a text response to the queue
     * @param content Text content
     */
    void addResponse(const std::string& content);

    /**
     * @brief Clear all queued responses
     */
    void clearResponses();

    /**
     * @brief Get number of queued responses
     */
    size_t getQueueSize() const;

    /**
     * @brief Enable/disable auto-looping responses
     * @param enable If true, responses loop when queue is exhausted
     *
     * Thread-safe: This method is thread-safe.
     */
    void setAutoLoop(bool enable);

private:
    mutable std::mutex m_mutex;
    std::queue<Response> m_responses;
    bool m_autoLoop = false;

    /**
     * @brief Create default multi-step ReAct responses
     */
    static std::queue<Response> createDefaultResponses();
};

} // namespace agent_engine

#endif // AGENT_ENGINE_LLM_PROVIDERS_FAKE_LLM_PROVIDER_H
