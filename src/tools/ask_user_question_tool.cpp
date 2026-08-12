#include "agent_engine/tools/ask_user_question_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>

namespace agent_engine {

using json = nlohmann::json;

constexpr int MAX_QUESTIONS = 4;
constexpr int MIN_OPTIONS = 2;
constexpr int MAX_OPTIONS = 4;
constexpr int MAX_HEADER_WIDTH = 12;

AskUserQuestionTool::AskUserQuestionTool(
    std::function<void(const Question& question,
                       std::function<void(const QuestionAnswer&)> respond)> callback)
    : m_userInputCallback(std::move(callback)) {
    LOG_INFO("AgentEngine", "[AskUserQuestionTool] Initialized");
}

Tool::Info AskUserQuestionTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "question": {
                "type": "string",
                "description": "The complete question to ask the user. Should be clear, specific, and end with a question mark."
            },
            "header": {
                "type": "string",
                "maxLength": 12,
                "description": "Very short label displayed as a chip/tag. Examples: 'Auth method', 'Library', 'Approach'."
            },
            "options": {
                "type": "array",
                "minItems": 2,
                "maxItems": 4,
                "items": {
                    "type": "object",
                    "properties": {
                        "label": {
                            "type": "string",
                            "description": "The display text for this option (1-5 words)"
                        },
                        "description": {
                            "type": "string",
                            "description": "Explanation of what this option means"
                        },
                        "preview": {
                            "type": "string",
                            "description": "Optional preview content for this option"
                        }
                    },
                    "required": ["label", "description"]
                }
            },
            "multi_select": {
                "type": "boolean",
                "default": false,
                "description": "Set to true to allow multiple selections"
            }
        },
        "required": ["question", "header", "options"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = true;  // Always requires user interaction
    return info;
}

bool AskUserQuestionTool::validateInput(const AskUserQuestionInput& input) {
    // Check question count
    if (input.questions.empty() || input.questions.size() > MAX_QUESTIONS) {
        LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Invalid question count: " << input.questions.size());
        return false;
    }

    // Track unique question texts
    std::set<std::string> questionTexts;

    for (const auto& q : input.questions) {
        // Check for duplicate questions
        if (questionTexts.count(q.question)) {
            LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Duplicate question: " << q.question);
            return false;
        }
        questionTexts.insert(q.question);

        // Check option count
        if (q.options.size() < MIN_OPTIONS || q.options.size() > MAX_OPTIONS) {
            LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Invalid option count for question '" << q.question
                 << "': " << q.options.size());
            return false;
        }

        // Check header width
        if (q.header.length() > MAX_HEADER_WIDTH) {
            LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Header too long: " << q.header);
            return false;
        }

        // Check for duplicate option labels within a question
        std::set<std::string> labels;
        for (const auto& opt : q.options) {
            if (labels.count(opt.label)) {
                LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Duplicate option label: " << opt.label);
                return false;
            }
            labels.insert(opt.label);

            // Label should not be empty
            if (opt.label.empty()) {
                LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Empty option label");
                return false;
            }
        }
    }

    return true;
}

std::vector<std::string> AskUserQuestionTool::optionsToChoices(
    const std::vector<QuestionOption>& options) {
    std::vector<std::string> choices;
    choices.reserve(options.size());
    for (const auto& opt : options) {
        choices.push_back(opt.label);
    }
    return choices;
}

std::string AskUserQuestionTool::parseResponse(
    const std::string& response,
    const std::vector<QuestionOption>& options,
    bool multiSelect) {
    // Legacy method - delegates to parseQuestionAnswer and converts back to string
    QuestionAnswer ans = parseQuestionAnswer(response, options, multiSelect);
    return ans.toString();
}

QuestionAnswer AskUserQuestionTool::parseQuestionAnswer(
    const std::string& response,
    const std::vector<QuestionOption>& options,
    bool multiSelect) {
    if (!multiSelect) {
        // Single select - check if it's "Other" (custom input)
        bool isOther = true;
        for (const auto& opt : options) {
            if (opt.label == response) {
                isOther = false;
                break;
            }
        }
        if (isOther && !response.empty()) {
            QuestionAnswer ans;
            ans.is_custom = true;
            ans.custom_text = response;
            ans.selections = {response};
            return ans;
        }
        return QuestionAnswer::single(response);
    }

    // Multi-select - response is comma-separated
    std::vector<std::string> selections;
    std::istringstream ss(response);
    std::string token;
    while (std::getline(ss, token, ',')) {
        // Trim whitespace
        size_t start = token.find_first_not_of(" \t");
        size_t end = token.find_last_not_of(" \t");
        if (start != std::string::npos && end != std::string::npos) {
            token = token.substr(start, end - start + 1);
        }
        selections.push_back(token);
    }

    // Validate selections
    std::set<std::string> validLabels;
    for (const auto& opt : options) {
        validLabels.insert(opt.label);
    }

    std::vector<std::string> validSelections;
    for (const auto& sel : selections) {
        if (validLabels.count(sel) || sel == "Other") {
            validSelections.push_back(sel);
        }
    }

    return QuestionAnswer::multiple(validSelections);
}

Future<ToolResult> AskUserQuestionTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input
        json input = json::parse(input_json);
        AskUserQuestionInput askInput = input.get<AskUserQuestionInput>();

        // Validate input
        if (!validateInput(askInput)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Invalid input: validation failed";
            future.set(result);
            return future;
        }

        LOG_INFO("AgentEngine", "[AskUserQuestionTool] Processing " << askInput.questions.size() << " questions");

        // Check if we have pre-filled answers
        if (askInput.answers && !askInput.answers->empty()) {
            // Use provided answers
            AskUserQuestionOutput output;
            output.questions = askInput.questions;
            output.answers = *askInput.answers;
            output.annotations = askInput.annotations;

            ToolResult result;
            result.success = true;
            result.result = json(output).dump();
            future.set(result);
            LOG_INFO("AgentEngine", "[AskUserQuestionTool] Used pre-filled answers");
            return future;
        }

        // Check if we have a callback to get user input
        if (!m_userInputCallback) {
            ToolResult result;
            result.success = false;
            result.error_message = "No user input callback configured";
            future.set(result);
            LOG_ERROR("AgentEngine", "[AskUserQuestionTool] No user input callback");
            return future;
        }

        // Process each question and collect answers
        AskUserQuestionOutput output;
        output.questions = askInput.questions;

        for (const auto& q : askInput.questions) {
            // Create a promise/future for synchronous waiting
            auto responseFuture = std::make_shared<Future<QuestionAnswer>>();

            // Call the user input callback with Question struct
            m_userInputCallback(q, [responseFuture](const QuestionAnswer& answer) {
                responseFuture->set(answer);
            });

            // Wait for response (blocking)
            try {
                QuestionAnswer answer = responseFuture->get(std::chrono::seconds(300));
                // Store both legacy and structured answers
                output.answers[q.question] = answer.toString();
                output.structured_answers[q.question] = answer;
                LOG_INFO("AgentEngine", "[AskUserQuestionTool] Got answer for '" << q.question << "': " << answer.toString());
            } catch (const std::exception& e) {
                LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Timeout waiting for response to: " << q.question);
                ToolResult result;
                result.success = false;
                result.error_message = std::string("Timeout waiting for user response: ") + e.what();
                future.set(result);
                return future;
            }
        }

        // Copy annotations if provided
        output.annotations = askInput.annotations;

        // Success
        ToolResult result;
        result.success = true;
        result.result = json(output).dump();
        future.set(result);

        LOG_INFO("AgentEngine", "[AskUserQuestionTool] Successfully collected " << output.answers.size() << " answers");

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[AskUserQuestionTool] JSON error: " << e.what());
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Execution error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[AskUserQuestionTool] Error: " << e.what());
    }

    return future;
}

void AskUserQuestionTool::setUserInputCallback(
    std::function<void(const Question& question,
                       std::function<void(const QuestionAnswer&)> respond)> callback) {
    m_userInputCallback = std::move(callback);
    LOG_INFO("AgentEngine", "[AskUserQuestionTool] User input callback set");
}

PermissionCheckResult AskUserQuestionTool::checkPermissions(const std::string& input_json) const {
    // Following TypeScript pattern:
    // async checkPermissions(input) {
    //   return {
    //     behavior: 'ask' as const,
    //     message: 'Answer questions?',
    //     updatedInput: input
    //   };
    // }
    (void)input_json;  // Input is passed through unchanged
    LOG_DEBUG("AgentEngine", "[AskUserQuestionTool] checkPermissions: returning ASK behavior");
    return PermissionCheckResult::ask("Answer questions?", input_json);
}

} // namespace agent_engine
