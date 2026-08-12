#include "agent_engine/llm/llm_manager.h"
#include <stdexcept>
#include "utils/logger.h"

namespace agent_engine {

LLMManager::LLMManager() {
    // Providers must be explicitly registered by the user
    LOG_INFO("AgentEngine", "[LLMManager] constructed (no providers registered yet)");
}

LLMManager::~LLMManager() = default;

void LLMManager::registerProvider(const std::string& name, std::unique_ptr<LLMProvider> provider) {
    if (!provider) {
        throw std::invalid_argument("Provider cannot be null");
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_providers[name] = std::move(provider);

    // If this is the first provider, make it default
    if (m_defaultProvider.empty()) {
        m_defaultProvider = name;
        LOG_INFO("AgentEngine", "[LLMManager] registerProvider: registered '"
                                  << name << "' and set it as default (first provider)");
    } else {
        LOG_INFO("AgentEngine", "[LLMManager] registerProvider: registered '"
                                  << name << "' (default remains '" << m_defaultProvider << "')");
    }
}

void LLMManager::unregisterProvider(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_providers.find(name);
    if (it != m_providers.end()) {
        m_providers.erase(it);

        // Update default if needed
        if (m_defaultProvider == name) {
            m_defaultProvider = m_providers.empty() ? "" : m_providers.begin()->first;
            LOG_INFO("AgentEngine", "[LLMManager] unregisterProvider: removed default '"
                                      << name << "'; new default='"
                                      << (m_defaultProvider.empty() ? "<none>" : m_defaultProvider)
                                      << "'");
        } else {
            LOG_INFO("AgentEngine", "[LLMManager] unregisterProvider: removed '" << name << "'");
        }
    } else {
        LOG_WARN("AgentEngine", "[LLMManager] unregisterProvider: '" << name << "' was not registered");
    }
}

LLMProvider* LLMManager::getProvider(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_providers.find(name);
    if (it != m_providers.end()) {
        return it->second.get();
    }

    LOG_WARN("AgentEngine", "[LLMManager] getProvider: no provider registered as '" << name << "'");
    return nullptr;
}

LLMProvider* LLMManager::getDefaultProvider() {
    std::lock_guard<std::mutex> lock(m_mutex);

    if (m_defaultProvider.empty()) {
        LOG_WARN("AgentEngine", "[LLMManager] getDefaultProvider: no default provider set");
        return nullptr;
    }

    auto it = m_providers.find(m_defaultProvider);
    if (it != m_providers.end()) {
        return it->second.get();
    }

    LOG_WARN("AgentEngine", "[LLMManager] getDefaultProvider: default '" << m_defaultProvider
                              << "' is set but not registered");
    return nullptr;
}

bool LLMManager::setDefaultProvider(const std::string& name) {
    std::lock_guard<std::mutex> lock(m_mutex);

    auto it = m_providers.find(name);
    if (it != m_providers.end()) {
        m_defaultProvider = name;
        LOG_INFO("AgentEngine", "[LLMManager] setDefaultProvider: default is now '" << name << "'");
        return true;
    }

    LOG_WARN("AgentEngine", "[LLMManager] setDefaultProvider: '" << name << "' not registered, default unchanged");
    return false;
}

std::vector<std::string> LLMManager::getRegisteredProviders() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::string> names;
    for (const auto& [name, provider] : m_providers) {
        names.push_back(name);
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] getRegisteredProviders: " << names.size()
                              << " provider(s), default='" << m_defaultProvider << "'");
    return names;
}

LLMProvider::Response LLMManager::chat(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getDefaultProvider();
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chat: no default provider configured");
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "No default provider configured";
        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chat: default provider, "
                              << messages.size() << " message(s), " << tools.size() << " tool(s)");
    return provider->chat(messages, system, tools);
}

LLMProvider::Response LLMManager::chat(
    const std::string& providerName,
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getProvider(providerName);
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chat: provider not found: " << providerName);
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "Provider not found: " + providerName;
        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chat: provider '" << providerName
                              << "', " << messages.size() << " message(s), " << tools.size() << " tool(s)");
    return provider->chat(messages, system, tools);
}

LLMProvider::Response LLMManager::chatStream(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getDefaultProvider();
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chatStream: no default provider configured");
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "No default provider configured";

        // Still call callback with error
        if (callback) {
            LLMProvider::StreamChunk chunk;
            chunk.success = false;
            chunk.error_message = response.error_message;
            chunk.is_done = true;
            callback(chunk);
        }

        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chatStream: default provider, "
                              << messages.size() << " message(s), " << tools.size() << " tool(s)");
    return provider->chatStream(messages, callback, system, tools);
}

LLMProvider::Response LLMManager::chatStream(
    const std::string& providerName,
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getProvider(providerName);
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chatStream: provider not found: " << providerName);
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "Provider not found: " + providerName;

        // Still call callback with error
        if (callback) {
            LLMProvider::StreamChunk chunk;
            chunk.success = false;
            chunk.error_message = response.error_message;
            chunk.is_done = true;
            callback(chunk);
        }

        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chatStream: provider '" << providerName
                              << "', " << messages.size() << " message(s), " << tools.size() << " tool(s)");
    return provider->chatStream(messages, callback, system, tools);
}

std::map<std::string, bool> LLMManager::healthCheckAll() {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::map<std::string, bool> results;
    for (const auto& [name, provider] : m_providers) {
        results[name] = provider->healthCheck();
        LOG_INFO("AgentEngine", "[LLMManager] healthCheckAll: '" << name
                                  << "' -> " << (results[name] ? "healthy" : "unhealthy"));
    }

    return results;
}

bool LLMManager::healthCheck(const std::string& name) {
    LLMProvider* provider = getProvider(name);
    if (!provider) {
        LOG_WARN("AgentEngine", "[LLMManager] healthCheck: provider not found: " << name);
        return false;
    }

    bool ok = provider->healthCheck();
    LOG_INFO("AgentEngine", "[LLMManager] healthCheck: '" << name << "' -> " << (ok ? "healthy" : "unhealthy"));
    return ok;
}

LLMProvider::Response LLMManager::chatWithSystemBlocks(
    const std::vector<Message>& messages,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getDefaultProvider();
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chatWithSystemBlocks: no default provider configured");
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "No default provider configured";
        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chatWithSystemBlocks: default provider, "
                              << messages.size() << " message(s), " << systemBlocks.size()
                              << " system block(s), " << tools.size() << " tool(s)");
    return provider->chatWithSystemBlocks(messages, systemBlocks, tools);
}

LLMProvider::Response LLMManager::chatWithSystemBlocks(
    const std::string& providerName,
    const std::vector<Message>& messages,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools
) {
    LLMProvider* provider = getProvider(providerName);
    if (!provider) {
        LOG_ERROR("AgentEngine", "[LLMManager] chatWithSystemBlocks: provider not found: " << providerName);
        LLMProvider::Response response;
        response.success = false;
        response.error_message = "Provider not found: " + providerName;
        return response;
    }

    LOG_DEBUG("AgentEngine", "[LLMManager] chatWithSystemBlocks: provider '" << providerName
                              << "', " << messages.size() << " message(s), " << systemBlocks.size()
                              << " system block(s), " << tools.size() << " tool(s)");
    return provider->chatWithSystemBlocks(messages, systemBlocks, tools);
}

} // namespace agent_engine
