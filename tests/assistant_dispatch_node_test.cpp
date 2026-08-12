#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <variant>
#include <vector>

#include "agent_engine/nodes/assistant_dispatch_node.h"
#include "agent_engine/nodes/final_response_node.h"
#include "agent_engine/runtime/agent_events.h"
#include "core/blackboard.h"
#include "core/event_bus.h"
#include "core/graph_edge.h"

namespace agent_engine {
namespace {

ChatCompletionResponse mixedResponse(const std::string& callId) {
    ChatCompletionResponse response;
    response.finishReason = "tool_calls";

    Message assistant;
    assistant.role = MessageRole::ASSISTANT;
    assistant.content = "I will inspect the file before answering.";
    assistant.tool_name = "Read";
    assistant.tool_input = R"({"path":"README.md"})";
    assistant.tool_call_id = callId;
    response.messages.push_back(std::move(assistant));
    return response;
}

TEST(AssistantDispatchNodeTest,
     PublishesMixedAssistantContentOnceAndContinuesToolBranch) {
    graphflow::core::EventBus mainBus;
    graphflow::core::EventBus inputBus;
    graphflow::core::Blackboard blackboard;
    auto context = std::make_shared<AgentRuntimeContext>(AgentConfig{});
    const auto admission = context->executionGate().trySubmit();
    ASSERT_EQ(admission.result.status, SubmitStatus::Accepted);
    context->session().turn.queryId = "query-1";

    AssistantDispatchNode node(
        "dispatch", &mainBus, &blackboard, context);
    node.addSubEdge(graphflow::core::GraphEdge::connect(
        "llm", "dispatch", "FlowToken", &inputBus));

    std::vector<RequestProgress> progressEvents;
    mainBus.subscribeAll<WorkflowPublicEvent>(
        std::string(AgentWorkflowTopics::Progress),
        [&](WorkflowPublicEvent& event) {
            if (const auto* progress =
                    std::get_if<RequestProgress>(&event.event)) {
                progressEvents.push_back(*progress);
            }
        });

    ASSERT_TRUE(node.init());

    auto publishCompletion = [&](ChatCompletionResponse response,
                                 bool contentAlreadyEmitted) {
        auto payload = std::make_shared<FlowPayload>();
        payload->completion = std::move(response);
        payload->completionContentProgressEmitted = contentAlreadyEmitted;
        inputBus.publish(
            "llm->dispatch", FlowToken{admission.generation, payload});
    };

    // No earlier streaming progress: dispatch must surface the text even
    // though the same assistant message also requests a tool.
    publishCompletion(mixedResponse("call-1"), false);
    ASSERT_EQ(progressEvents.size(), 1u);
    EXPECT_EQ(progressEvents[0].requestId, admission.generation);
    EXPECT_EQ(progressEvents[0].category, ProgressCategory::Content);
    EXPECT_EQ(progressEvents[0].text,
              "I will inspect the file before answering.");
    EXPECT_EQ(progressEvents[0].queryId, "query-1");

    // A streaming callback already delivered the same content: dispatch must
    // not duplicate it.
    publishCompletion(mixedResponse("call-2"), true);
    EXPECT_EQ(progressEvents.size(), 1u);

    // Both assistant tool-call messages still reached conversation history,
    // proving content publication did not divert the tool branch.
    ASSERT_EQ(context->session().messages.size(), 2u);
    EXPECT_EQ(context->session().messages[0].tool_call_id, "call-1");
    EXPECT_EQ(context->session().messages[1].tool_call_id, "call-2");

    node.release();
}

TEST(AssistantDispatchNodeTest,
     PublishesToolCallsAsynchronouslyOnlyToTheUnconditionalEdge) {
    graphflow::core::EventBus mainBus;
    graphflow::core::EventBus inputBus;
    graphflow::core::EventBus toolBus;
    graphflow::core::EventBus finalBus;
    graphflow::core::EventBus errorBus;
    graphflow::core::Blackboard blackboard;
    auto context = std::make_shared<AgentRuntimeContext>(AgentConfig{});
    const auto admission = context->executionGate().trySubmit();
    ASSERT_EQ(admission.result.status, SubmitStatus::Accepted);

    AssistantDispatchNode node(
        "dispatch", &mainBus, &blackboard, context);
    node.addSubEdge(graphflow::core::GraphEdge::connect(
        "llm", "dispatch", "FlowToken", &inputBus));
    node.addPubEdge(graphflow::core::GraphEdge::connect(
        "dispatch", "tool", "FlowToken", &toolBus));
    node.addPubEdge(graphflow::core::GraphEdge::connect(
        "dispatch", "final", "FlowToken", &finalBus, "final"));
    node.addPubEdge(graphflow::core::GraphEdge::connect(
        "dispatch", "error", "FlowToken", &errorBus, "error"));

    std::mutex mutex;
    std::condition_variable cv;
    std::vector<std::string> receivedIds;
    std::atomic<int> finalCount{0};
    std::atomic<int> errorCount{0};
    toolBus.subscribeAll<FlowToken>(
        "dispatch->tool", [&](FlowToken& event) {
            if (event.payload && event.payload->toolCalls) {
                std::lock_guard<std::mutex> lock(mutex);
                for (const auto& call : *event.payload->toolCalls) {
                    receivedIds.push_back(call.tool_call_id);
                }
            }
            cv.notify_all();
        });
    finalBus.subscribeAll<FlowToken>(
        "dispatch->final", [&](FlowToken&) { ++finalCount; });
    errorBus.subscribeAll<FlowToken>(
        "dispatch->error", [&](FlowToken&) { ++errorCount; });

    ASSERT_TRUE(node.init());
    auto payload = std::make_shared<FlowPayload>();
    payload->completion = mixedResponse("call-async");
    inputBus.publish(
        "llm->dispatch", FlowToken{admission.generation, payload});

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(2), [&] {
            return !receivedIds.empty();
        }));
    }
    toolBus.close();
    toolBus.drain();

    ASSERT_EQ(receivedIds.size(), 1u);
    EXPECT_EQ(receivedIds.front(), "call-async");
    EXPECT_EQ(finalCount.load(), 0);
    EXPECT_EQ(errorCount.load(), 0);

    node.release();
}

TEST(FinalResponseNodeTest, PublishesContentProgressBeforeCompletion) {
    graphflow::core::EventBus mainBus;
    graphflow::core::EventBus inputBus;
    graphflow::core::Blackboard blackboard;
    auto context = std::make_shared<AgentRuntimeContext>(AgentConfig{});
    const auto admission = context->executionGate().trySubmit();
    ASSERT_EQ(admission.result.status, SubmitStatus::Accepted);
    context->session().turn.queryId = "query-final";
    context->session().turn.currentUsage.total_tokens = 9;

    FinalResponseNode node("final", &mainBus, &blackboard, context);
    node.addSubEdge(graphflow::core::GraphEdge::connect(
        "dispatch", "final", "FlowToken", &inputBus, "final"));

    std::vector<std::string> eventOrder;
    RequestProgress progress;
    RequestCompleted completed;
    mainBus.subscribeAll<WorkflowPublicEvent>(
        std::string(AgentWorkflowTopics::Progress),
        [&](WorkflowPublicEvent& event) {
            progress = std::get<RequestProgress>(event.event);
            eventOrder.push_back("progress");
        });
    mainBus.subscribeAll<WorkflowPublicEvent>(
        std::string(AgentWorkflowTopics::RequestCompleted),
        [&](WorkflowPublicEvent& event) {
            completed = std::get<RequestCompleted>(event.event);
            eventOrder.push_back("completed");
        });

    ASSERT_TRUE(node.init());
    auto payload = std::make_shared<FlowPayload>();
    payload->finalContent = "Final answer";
    inputBus.publish(
        "dispatch->final", FlowToken{admission.generation, payload});

    ASSERT_EQ(eventOrder,
              (std::vector<std::string>{"progress", "completed"}));
    EXPECT_EQ(progress.text, "Final answer");
    EXPECT_EQ(progress.category, ProgressCategory::Content);
    EXPECT_EQ(progress.queryId, "query-final");
    EXPECT_EQ(completed.content, "Final answer");
    EXPECT_EQ(completed.usage.total_tokens, 9);

    node.release();
}

}  // namespace
}  // namespace agent_engine
