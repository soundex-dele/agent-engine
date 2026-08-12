#include "agent_engine/composition/agent_runtime_dependencies.h"

namespace agent_engine {

// AgentRuntimeDependencies is a header-only aggregate of shared_ptr handles
// (see header). This translation unit exists so the type has a stable address
// for out-of-line use and so future factory/builder logic has a home. It is
// intentionally empty for now; do not add behavior here that callers cannot
// reason about from the header alone.

}  // namespace agent_engine
