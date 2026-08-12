#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "agent_engine/agent_engine.h"
#include "agent_engine/composition/agent_runtime_dependencies.h"
#include "agent_engine/tools/permission_manager.h"
#include "agent_engine/tools/tool_manager.h"

namespace agent_engine {
namespace {

class RecordingTool final : public Tool {
public:
    explicit RecordingTool(int& calls, PermissionLevel level)
        : calls_(calls), level_(level) {}

    Info getInfo() const override {
        return Info{"recording", "test tool", R"({"type":"object"})",
                    level_, false};
    }

    Future<ToolResult> execute(const std::string&) override {
        ++calls_;
        Future<ToolResult> future;
        ToolResult result;
        result.success = true;
        result.result = R"({"ok":true})";
        future.set(result);
        return future;
    }

private:
    int& calls_;
    PermissionLevel level_;
};

TEST(PermissionFlowTest, DirectPromptLevelExecutionIsBlockedWithoutApproval) {
    auto permissions = std::make_shared<PermissionManager>();
    ToolManager tools(permissions);
    int calls = 0;
    tools.registerTool("recording", std::make_unique<RecordingTool>(
                                         calls, PermissionLevel::EXECUTION));

    const auto result = tools.execute("recording", "{}").get();

    EXPECT_FALSE(result.success);
    EXPECT_EQ(calls, 0);
    EXPECT_NE(result.error_message.find("Permission required"), std::string::npos);
}

TEST(PermissionFlowTest, ExplicitApprovalExecutesPromptLevelToolOnce) {
    auto permissions = std::make_shared<PermissionManager>();
    ToolManager tools(permissions);
    int calls = 0;
    tools.registerTool("recording", std::make_unique<RecordingTool>(
                                         calls, PermissionLevel::EXECUTION));
    ToolExecutionContext context;
    context.permission_granted = true;

    const auto result = tools.execute("recording", "{}", context).get();

    EXPECT_TRUE(result.success);
    EXPECT_EQ(calls, 1);
}

AgentConfig externalToolConfig() {
    AgentConfig config;
    config.fakeProvider = true;
    config.llm.provider = "fake";
    config.tools.permissions = false;
    config.workflowConfigFile =
        std::string(GRAPHFLOW_SOURCE_DIR) +
        "/examples/agent_workflow.json";
    return config;
}

TEST(ExternalToolFactoryTest, InstallsAndExecutesToolForEveryNewAgent) {
    ProductionAgentFactory factory;
    int calls = 0;
    ExternalToolDefinition definition;
    definition.name = "PythonEcho";
    definition.description = "Echo test input";
    definition.inputSchema = R"({"type":"object"})";
    definition.permission = PermissionLevel::SAFE;
    ASSERT_TRUE(factory.registerExternalTool(
        definition,
        [&](const std::string& input, const ToolExecutionContext&) {
            ++calls;
            ToolResult result;
            result.success = true;
            result.result = input;
            return result;
        }).empty());

    auto first = factory.create(externalToolConfig());
    auto second = factory.create(externalToolConfig());
    ASSERT_TRUE(first->dependencies().tools->hasTool("PythonEcho"));
    ASSERT_TRUE(second->dependencies().tools->hasTool("PythonEcho"));

    EXPECT_TRUE(first->dependencies().tools->execute(
        "PythonEcho", R"({"value":1})").get().success);
    EXPECT_TRUE(second->dependencies().tools->execute(
        "PythonEcho", R"({"value":2})").get().success);
    EXPECT_EQ(calls, 2);
}

TEST(ExternalToolFactoryTest, RejectsInvalidDuplicateAndBuiltInNames) {
    ProductionAgentFactory factory;
    ExternalToolDefinition definition;
    definition.name = "Custom";
    definition.description = "A custom tool";
    definition.inputSchema = R"({"type":"object"})";
    auto handler = [](const std::string&, const ToolExecutionContext&) {
        return ToolResult{};
    };

    EXPECT_TRUE(factory.registerExternalTool(definition, handler).empty());
    EXPECT_FALSE(factory.registerExternalTool(definition, handler).empty());
    definition.name = "Bash";
    EXPECT_FALSE(factory.registerExternalTool(definition, handler).empty());
    definition.name = "BrokenSchema";
    definition.inputSchema = "[]";
    EXPECT_FALSE(factory.registerExternalTool(definition, handler).empty());
}

}  // namespace
}  // namespace agent_engine
