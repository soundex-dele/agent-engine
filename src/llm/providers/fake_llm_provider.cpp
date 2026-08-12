#include "agent_engine/llm/providers/fake_llm_provider.h"
#include <nlohmann/json.hpp>
#include "utils/logger.h"

namespace agent_engine {

FakeLLMProvider::FakeLLMProvider()
    : m_responses(createDefaultResponses()) {
    LOG_INFO("AgentEngine", "[FakeLLMProvider] constructed with "
                              << m_responses.size()
                              << " default scripted response(s), autoLoop="
                              << (m_autoLoop ? "true" : "false"));
}

FakeLLMProvider::FakeLLMProvider(const std::queue<LLMProvider::Response>& responses)
    : m_responses(responses) {
    LOG_INFO("AgentEngine", "[FakeLLMProvider] constructed with "
                              << m_responses.size()
                              << " caller-supplied response(s)");
}

LLMProvider::Response FakeLLMProvider::chat(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_INFO("AgentEngine", "[FakeLLMProvider] chat: "
                              << messages.size() << " message(s), "
                              << tools.size() << " tool(s), queue="
                              << m_responses.size() << ", autoLoop="
                              << (m_autoLoop ? "true" : "false"));

    LLMProvider::Response response;

    if (m_responses.empty()) {
        if (m_autoLoop && !createDefaultResponses().empty()) {
            LOG_INFO("AgentEngine", "[FakeLLMProvider] chat: queue empty, autoLoop re-seeding default responses");
            m_responses = createDefaultResponses();
        } else {
            LOG_WARN("AgentEngine", "[FakeLLMProvider] chat: queue empty (autoLoop off), serving fallback stub response");
            response.success = true;
            response.content = "I'm sorry, I don't have a response for that.";
            response.finish_reason = "stop";
            return response;
        }
    }

    response = m_responses.front();
    m_responses.pop();

    LOG_INFO("AgentEngine", "[FakeLLMProvider] chat: served scripted response (finish='"
                              << response.finish_reason << "', content="
                              << response.content.size() << " bytes, tool_calls="
                              << response.tool_calls.size()
                              << ", remaining=" << m_responses.size() << ")");
    for (std::size_t i = 0; i < response.tool_calls.size(); ++i) {
        LOG_DEBUG("AgentEngine", "[FakeLLMProvider] chat: tool_call["
                                     << i << "] name='"
                                     << response.tool_calls[i].tool_name
                                     << "' id='" << response.tool_calls[i].tool_call_id
                                     << "'");
    }

    return response;
}

LLMProvider::Response FakeLLMProvider::chatStream(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    LOG_DEBUG("AgentEngine", "[FakeLLMProvider] chatStream: delegating to chat() then synthesizing a single done chunk");
    LLMProvider::Response response = chat(messages, system, tools);

    if (callback) {
        StreamChunk chunk;
        chunk.content = response.content;
        chunk.model = response.model;
        chunk.is_done = true;
        chunk.finish_reason = response.finish_reason;
        chunk.token_usage = response.token_usage;
        chunk.success = response.success;
        chunk.error_message = response.error_message;

        callback(chunk);
    }

    return response;
}

void FakeLLMProvider::addResponse(const LLMProvider::Response& response) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_responses.push(response);
    LOG_DEBUG("AgentEngine", "[FakeLLMProvider] addResponse(response): queued, size now "
                              << m_responses.size());
}

void FakeLLMProvider::addResponse(const std::string& content) {
    LLMProvider::Response response;
    response.success = true;
    response.content = content;
    response.finish_reason = "stop";
    response.model = getDefaultModel();
    addResponse(response);
}

void FakeLLMProvider::clearResponses() {
    std::lock_guard<std::mutex> lock(m_mutex);
    LOG_DEBUG("AgentEngine", "[FakeLLMProvider] clearResponses: dropping "
                              << m_responses.size() << " response(s)");
    while (!m_responses.empty()) {
        m_responses.pop();
    }
}

size_t FakeLLMProvider::getQueueSize() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_responses.size();
}

void FakeLLMProvider::setAutoLoop(bool enable) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_autoLoop = enable;
    LOG_INFO("AgentEngine", "[FakeLLMProvider] setAutoLoop(" << (enable ? "true" : "false") << ")");
}

std::queue<LLMProvider::Response> FakeLLMProvider::createDefaultResponses() {
    std::queue<LLMProvider::Response> responses;

    // Response 1: Ask the user a multiple-choice question via the
    // AskUserQuestion tool. This exercises the ask_user pause/resume path:
    // AssistantDispatchNode routes the toolCalls onto the main-flow edge,
    // ToolHandlingNode pauses on the user-interaction tool, the CLI shows the
    // question, and resume() drives the answer back.
    LLMProvider::Response r1;
    r1.success = true;
    r1.thinking = "The user said hello. Before I can do anything useful I need to know which approach they want, so I'll ask a clarifying question.";
    r1.content = "I need to know your preference before proceeding.";
    r1.finish_reason = "tool_calls";
    r1.model = "fake-model";
    r1.token_usage = {10, 50, 60};
    {
        ToolCall ask;
        ask.tool_name = "AskUserQuestion";
        ask.tool_input =
            R"({"question":"Which approach would you like to take?",)"
            R"("header":"Approach",)"
            R"("options":[)"
            R"({"label":"Option A","description":"Continue with the default approach"},)"
            R"({"label":"Option B","description":"Use an alternative method"},)"
            R"({"label":"Option C","description":"Cancel the operation"}],)"
            R"("multi_select":false})";
        ask.tool_call_id = "tool_ask_001";
        r1.tool_calls.push_back(ask);
    }
    responses.push(r1);

    // Response 2: Tool call action
    LLMProvider::Response r2;
    r2.success = true;
    r2.thinking = "The user picked Option A. To proceed I need to read a file to gather information, so I'll call the Read tool.";
    r2.content = "I'll help you with that task. Let me use the appropriate tool to gather more information.";
    r2.finish_reason = "tool_calls";
    r2.model = "fake-model";
    r2.token_usage = {15, 40, 55};

    ToolCall tool_call;
    tool_call.tool_name = "Read";
    tool_call.tool_input = R"({"path": "engine/agent_engine/examples/agent_workflow_config.fake.json"})";
    tool_call.tool_call_id = "tool_001";
    r2.tool_calls.push_back(tool_call);
    responses.push(r2);

    // Response 3: Final result
    LLMProvider::Response r3;
    r3.success = true;
    r3.thinking = "The Read tool returned the config file contents. I now have enough to summarize the work and give the user a final answer.";
    r3.content = "Based on the information gathered, I've completed the task successfully. Here's a summary of what was done:\n\n1. Analyzed the request\n2. Retrieved necessary information\n3. Processed the data\n4. Generated the final output\n\nThe task has been completed as requested.";
    r3.finish_reason = "stop";
    r3.model = "fake-model";
    r3.token_usage = {20, 80, 100};
    responses.push(r3);

    return responses;
}

} // namespace agent_engine
