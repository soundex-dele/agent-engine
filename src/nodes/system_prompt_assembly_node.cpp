#include "agent_engine/nodes/system_prompt_assembly_node.h"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "agent_engine/core/types.h"  // SystemPromptBlock, CacheControl
#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (members)
#include "agent_engine/runtime/agent_events.h"

namespace agent_engine {

namespace {

// ----------------------------------------------------------------------------
// buildEnvironmentSection
// ----------------------------------------------------------------------------
//
// A minimal static environment block: the process working directory and a
// short OS marker. It deliberately makes NO network calls and performs only
// cheap local reads. Returns an empty string if nothing useful could be
// obtained (the caller skips empty sections).
std::string buildEnvironmentSection() {
    std::string env = "[environment]\n";
    if (const char* cwd = std::getenv("PWD")) {
        if (cwd[0] != '\0') {
            env += std::string("working_directory: ") + cwd + "\n";
        }
    }
#ifdef _WIN32
    env += "os: windows";
#else
    env += "os: posix";
#endif
    return env;
}

// ----------------------------------------------------------------------------
// buildToolGuidanceSection
// ----------------------------------------------------------------------------
//
// Summarizes the registered tool set as a short guidance block. Returns empty
// if the tools dependency is null or no tools are registered.
std::string buildToolGuidanceSection(AgentRuntimeDependencies& deps) {
    if (!deps.tools) {
        return {};
    }
    auto infos = deps.tools->listTools();
    if (infos.empty()) {
        return {};
    }
    std::string section = "[tools]\n";
    section += "The following tools are available for use. Prefer the most "
               "specific tool for the task and pass well-formed JSON arguments.\n";
    for (const auto& info : infos) {
        section += "- ";
        section += info.name;
        if (!info.description.empty()) {
            section += ": ";
            section += info.description;
        }
        section += "\n";
    }
    return section;
}

// ----------------------------------------------------------------------------
// buildSkillsSection
// ----------------------------------------------------------------------------
//
// Summarizes the skills discovered this turn (session().turn.discoveredSkills)
// as a short block. Returns empty if no skills were discovered.
std::string buildSkillsSection(const AgentTurnContext& turn) {
    if (turn.discoveredSkills.empty()) {
        return {};
    }
    std::string section = "[skills]\n";
    section += "The following skills are available. Load a skill's instructions "
               "before relying on its behavior.\n";
    for (const auto& name : turn.discoveredSkills) {
        section += "- ";
        section += name;
        section += "\n";
    }
    return section;
}

}  // namespace

SystemPromptAssemblyNode::SystemPromptAssemblyNode(
    std::string name, graphflow::core::EventBus* bus,
    graphflow::core::Blackboard* blackboard,
    std::shared_ptr<AgentRuntimeContext> context,
    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool SystemPromptAssemblyNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Per the adopted linear topology (... -> FRC -> PromptAssembly),
    // the upstream maintenance chain advances via FlowToken edges, so this
    // node has a single FlowToken input edge. The assembled prompt is packed
    // into the output FlowToken's payload (payload->prompt) and the main flow
    // advances to ClawLLM.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFlow(token);
                });
        }
    }
    return true;
}

void SystemPromptAssemblyNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    // -- Build the sections in the confirmed stable order. -----------------
    // Each entry is { text, cacheKind }, where cacheKind selects the
    // SystemPromptBlock factory used when prompt caching is on:
    //   0 => no cache (create), 1 => global cache, 2 => org cache.
    struct Section {
        std::string text;
        int cacheKind;  // 0 none, 1 global, 2 org
    };
    std::vector<Section> sections;

    auto addIfNonEmpty = [&](const std::string& text, int cacheKind) {
        if (!text.empty()) {
            sections.push_back({text, cacheKind});
        }
    };

    // 1. Intro/system (legacy system_instruction) - global cache.
    addIfNonEmpty(
        session().turn.systemPromptOverride.empty()
            ? config().systemInstruction
            : session().turn.systemPromptOverride,
        1);
    // 2. Task/custom (custom_system_prompt) - global cache.
    addIfNonEmpty(config().customSystemPrompt, 1);
    // 3. Append (append_system_prompt) - no cache.
    addIfNonEmpty(config().appendSystemPrompt, 0);
    // 4. Memory mechanics (memory_mechanics_prompt) - no cache.
    addIfNonEmpty(config().memoryMechanicsPrompt, 0);
    // 5. Environment - no cache.
    addIfNonEmpty(buildEnvironmentSection(), 0);
    // 6. Tool guidance - org cache (only if tools registered).
    addIfNonEmpty(buildToolGuidanceSection(dependencies()), 2);
    // 7. Skills - no cache (only if discovered this turn).
    addIfNonEmpty(buildSkillsSection(session().turn), 0);
    // 8. FRC guidance - no cache (only if FRC enabled).
    if (config().history.frcEnabled) {
        addIfNonEmpty(
            "[history]\nOld tool result content may have been cleared to "
            "conserve context; rely on the most recent results.",
            0);
    }

    // -- Decide representation and store into the turn flow context. -------
    PreparedPrompt prepared;

    if (config().llm.promptCaching) {
        // Block form: one SystemPromptBlock per non-empty section, each with
        // its configured cache control. Skip empty blocks (already filtered).
        prepared.useBlocks = true;
        prepared.blocks.reserve(sections.size());
        for (const auto& s : sections) {
            agent_engine::SystemPromptBlock block;
            switch (s.cacheKind) {
                case 1:
                    block = agent_engine::SystemPromptBlock::withGlobalCache(
                        s.text, config().llm.cacheTtl);
                    break;
                case 2:
                    block = agent_engine::SystemPromptBlock::withOrgCache(
                        s.text, config().llm.cacheTtl);
                    break;
                default:
                    block = agent_engine::SystemPromptBlock::create(s.text);
                    break;
            }
            prepared.blocks.push_back(std::move(block));
        }
    } else {
        // Plain-text form: concatenate with "\n\n" separators.
        prepared.useBlocks = false;
        for (std::size_t i = 0; i < sections.size(); ++i) {
            if (!prepared.systemPrompt.empty()) {
                prepared.systemPrompt += "\n\n";
            }
            prepared.systemPrompt += sections[i].text;
        }
    }

    // Pack the assembled prompt into a FlowPayload and advance the main flow
    // with a FlowToken carrying the payload. ClawLLMNode pulls the prompt from
    // the token's payload instead of the turn flow context.
    auto payload = std::make_shared<FlowPayload>();
    payload->prompt = std::move(prepared);
    publishEdge<FlowToken>("FlowToken",
                           FlowToken{token.generation, std::move(payload)});
}

}  // namespace agent_engine
