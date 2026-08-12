// Compiled-in ("bundled") skill definitions + their registration.
//
// IMPORTANT: these definitions live in ONE translation unit and are registered
// via initBundledSkills(), which ProductionAgentFactory::create() calls. Do NOT
// revert to per-skill .cpp files with static BundledSkillRegistry::Registrar
// objects: agent_engine is a STATIC library, so the linker (/OPT:REF) drops any
// object file whose symbols nothing references, silently stripping such static
// registrars and leaving BundledSkillRegistry empty. The factory's call into
// initBundledSkills() anchors this TU so the registration always runs.

#include "agent_engine/skills/bundled_skills.h"

#include <mutex>

namespace agent_engine {

namespace {

const char* const VERIFY_SKILL_CONTENT = R"(
# Verify

## Overview

Verify that a code change does what it should by running tests and checks.

## When to Use

Use this skill after making code changes to verify:
- Unit tests pass
- Integration tests pass
- No regressions introduced
- Code style/lint checks pass

## Steps

1. **Identify affected tests**
   - Find tests related to the changed code
   - Consider both unit and integration tests

2. **Run relevant tests**
   - Execute test suite for affected modules
   - Check for flaky tests

3. **Analyze results**
   - Report passed/failed tests
   - Identify any regressions

4. **Report findings**
   - Summarize test results
   - Highlight any issues found

## Output

Provide a clear summary of:
- Tests run (count and types)
- Results (pass/fail)
- Any issues or concerns
- Recommendations for next steps
)";

const char* const DEBUG_SKILL_CONTENT = R"(
# Debug

## Overview

Systematically debug issues by analyzing symptoms, gathering evidence, and finding root causes.

## When to Use

Use this skill when:
- An error or unexpected behavior occurs
- Tests are failing unexpectedly
- Application crashes or hangs
- Performance issues arise

## Debug Process

### 1. Observe the Symptom

- What exactly is happening?
- When does it happen?
- What were you doing when it occurred?
- Is it reproducible?

### 2. Gather Evidence

- Check error messages and stack traces
- Review logs for relevant entries
- Examine recent changes
- Collect relevant data points

### 3. Form Hypotheses

- What could cause this symptom?
- List possible root causes
- Rank by likelihood

### 4. Test Hypotheses

- For each hypothesis:
  - Design a test to verify/falsify
  - Execute the test
  - Record results
- Narrow down to the most likely cause

### 5. Implement Fix

- Once root cause is identified:
  - Implement the fix
  - Verify the fix works
  - Add tests if applicable

## Output

Provide a structured report:
1. Symptom description
2. Evidence gathered
3. Hypotheses tested
4. Root cause identified
5. Fix implemented
6. Verification results
)";

std::once_flag g_bundledSkillsOnce;

}  // namespace

void initBundledSkills() {
    std::call_once(g_bundledSkillsOnce, [] {
        auto& registry = BundledSkillRegistry::instance();
        // Positional BundledSkillDefinition:
        //   {name, description, content, when_to_use, model, user_invocable}
        registry.registerSkill("verify", {
            "verify",
            "Verify that a code change does what it should by running tests",
            VERIFY_SKILL_CONTENT,
            "After making code changes to verify they work correctly",
            std::nullopt,  // model
            true           // user_invocable
        });
        registry.registerSkill("debug", {
            "debug",
            "Systematically debug issues by analyzing symptoms and finding root causes",
            DEBUG_SKILL_CONTENT,
            "When encountering bugs, errors, or unexpected behavior",
            std::nullopt,  // model
            true           // user_invocable
        });
    });
}

}  // namespace agent_engine
