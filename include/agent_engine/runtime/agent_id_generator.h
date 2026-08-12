#ifndef AGENT_WORKFLOW_RUNTIME_AGENT_ID_GENERATOR_H
#define AGENT_WORKFLOW_RUNTIME_AGENT_ID_GENERATOR_H

#include <string>

namespace agent_engine {

// ============================================================================
// AgentIdGenerator
// ============================================================================
//
// Generates RFC 4122 v4 UUID strings for agent identification. The manager
// (Task 9) uses a fresh id for every createAgent() call so multiple agents can
// run concurrently while each AgentWorkflow remains single-instance/serial.
//
// The id is a lowercase-hex dashed string of the form:
//   xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx
// where the 13th hex digit (version nibble) is always 4 and the 17th hex digit
// (variant nibble) is one of 8/9/a/b.
//
// `AgentId` is an alias for std::string defined in agent_events.h; this class
// is the only producer of id values. It is stateless: generate() may be called
// from any thread.
class AgentIdGenerator {
public:
    // Returns a fresh RFC 4122 v4 UUID string (lowercase hex, dashed).
    // Thread-safe: each call draws from a thread-local random engine.
    static std::string generate();
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_AGENT_ID_GENERATOR_H
