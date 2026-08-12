#ifndef AGENT_ENGINE_TOOLS_ASK_USER_QUESTION_TOOL_H
#define AGENT_ENGINE_TOOLS_ASK_USER_QUESTION_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <functional>
#include <map>

namespace agent_engine {

/**
 * @brief Tool for asking users multiple-choice questions
 *
 * Following TypeScript AskUserQuestionTool pattern from Claude Code.
 * This tool requires user interaction - it will block until the user responds.
 *
 * Key features:
 * - 1-4 questions per call
 * - 2-4 options per question
 * - Multi-select support
 * - Optional preview content for options
 * - "Other" option automatically provided by UI
 */
class AskUserQuestionTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "AskUserQuestion";
    static constexpr const char* TOOL_DESCRIPTION =
        "Ask the user multiple-choice questions. Use when you need user input to proceed.\n"
        "Supports 1-4 questions with 2-4 options each.\n"
        "Multi-select and custom 'Other' option support.";

    /**
     * @brief Constructor with optional user input callback
     * @param callback Function to call when user input is needed.
     *                 Receives Question struct and responds with QuestionAnswer.
     */
    explicit AskUserQuestionTool(
        std::function<void(const Question& question,
                          std::function<void(const QuestionAnswer&)> respond)> callback = nullptr
    );

    ~AskUserQuestionTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing questions
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    // ========================================================================
    // Self-Describing Properties (following TypeScript pattern)
    // ========================================================================

    /**
     * @brief This tool requires direct user interaction
     * Following TS: requiresUserInteraction() { return true }
     */
    bool requiresUserInteraction() const override {
        return true;
    }

    /**
     * @brief Ask user for permission to ask questions
     * Following TS: checkPermissions() { return { behavior: 'ask', message: 'Answer questions?' } }
     */
    PermissionCheckResult checkPermissions(const std::string& input_json) const override;

    /**
     * @brief Tool should defer execution (async)
     * Following TS: shouldDefer: true
     */
    bool shouldDefer() const override {
        return true;
    }

    /**
     * @brief Tool is concurrency safe
     * Following TS: isConcurrencySafe() { return true }
     */
    bool isConcurrencySafe() const override {
        return true;
    }

    /**
     * @brief Tool is read-only (no side effects)
     * Following TS: isReadOnly() { return true }
     */
    bool isReadOnly() const override {
        return true;
    }

    /**
     * @brief Set the user input callback
     * @param callback Function to call when user input is needed.
     *                 Receives Question struct and responds with QuestionAnswer.
     */
    void setUserInputCallback(
        std::function<void(const Question& question,
                          std::function<void(const QuestionAnswer&)> respond)> callback
    );

    /**
     * @brief Validate questions before execution
     * @param input Questions to validate
     * @return true if valid, false otherwise
     */
    static bool validateInput(const AskUserQuestionInput& input);

private:
    /**
     * @brief Convert options to choice strings for callback (legacy compatibility)
     */
    static std::vector<std::string> optionsToChoices(const std::vector<QuestionOption>& options);

    /**
     * @brief Parse user response into answer (legacy compatibility)
     */
    static std::string parseResponse(const std::string& response,
                                     const std::vector<QuestionOption>& options,
                                     bool multiSelect);

    /**
     * @brief Parse legacy string response into QuestionAnswer
     */
    static QuestionAnswer parseQuestionAnswer(const std::string& response,
                                              const std::vector<QuestionOption>& options,
                                              bool multiSelect);

    std::function<void(const Question& question,
                       std::function<void(const QuestionAnswer&)> respond)> m_userInputCallback;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_ASK_USER_QUESTION_TOOL_H
