#include "agent_engine/runtime/agent_runtime_context.h"

#include <utility>

#include "agent_engine/composition/agent_runtime_dependencies.h"  // full type

namespace agent_engine {

AgentRuntimeContext::AgentRuntimeContext(AgentConfig config)
    : m_config(std::move(config)),
      m_dependencies(std::make_shared<AgentRuntimeDependencies>()) {
    // m_dependencies is default-constructed (all-null handles) so dependencies()
    // never dereferences a null shared_ptr. The composition factory overwrites
    // it via setDependencies(...) before initialize().
}

AgentRuntimeDependencies& AgentRuntimeContext::dependencies() noexcept {
    return *m_dependencies;
}

const AgentRuntimeDependencies& AgentRuntimeContext::dependencies() const noexcept {
    return *m_dependencies;
}

void AgentRuntimeContext::setDependencies(
    std::shared_ptr<AgentRuntimeDependencies> d) noexcept {
    m_dependencies = std::move(d);
}

}  // namespace agent_engine
