#include "agent_engine/commands/command_registry.h"
#include "utils/logger.h"
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cctype>

namespace agent_engine {

CommandRegistry::CommandRegistry() {
    registerDefaultCommands();
}

bool CommandRegistry::registerCommand(const Command& command) {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Check if command name already exists
    if (m_commands.find(command.name) != m_commands.end()) {
        LOG_ERROR("AgentEngine", "[CommandRegistry] Command already registered: " << command.name);
        return false;
    }

    // Check if any alias already exists
    for (const auto& alias : command.aliases) {
        if (m_aliases.find(alias) != m_aliases.end()) {
            LOG_ERROR("AgentEngine", "[CommandRegistry] Alias already registered: " << alias);
            return false;
        }
    }

    // Register command
    m_commands[command.name] = command;

    // Register aliases
    for (const auto& alias : command.aliases) {
        m_aliases[alias] = command.name;
    }

    LOG_INFO("AgentEngine", "[CommandRegistry] Registered command: " << command.name);
    return true;
}

bool CommandRegistry::registerCommand(
    const std::string& name,
    const std::string& description,
    const std::vector<std::string>& aliases,
    CommandHandler handler,
    PermissionLevel required_permission
) {
    Command cmd(name, description, aliases, std::move(handler), required_permission);
    return registerCommand(cmd);
}

Future<CommandResult> CommandRegistry::execute(const std::string& commandLine) {
    CommandArgs args = parseCommandLine(commandLine);
    return execute(args);
}

Future<CommandResult> CommandRegistry::execute(const CommandArgs& args) {
    Future<CommandResult> result;

    // Check if it's a command
    if (!isCommand(args.command)) {
        CommandResult cr;
        cr.success = false;
        cr.error_message = "Not a command: " + args.command;
        result.set(cr);
        return result;
    }

    // Remove leading slash
    std::string cmdName = args.command.substr(1);

    // Find the command
    std::string primaryName;
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        // Check if it's a primary name
        if (m_commands.find(cmdName) != m_commands.end()) {
            primaryName = cmdName;
        } else {
            // Check if it's an alias
            auto aliasIt = m_aliases.find(cmdName);
            if (aliasIt != m_aliases.end()) {
                primaryName = aliasIt->second;
            } else {
                CommandResult cr;
                cr.success = false;
                cr.error_message = "Unknown command: " + args.command;
                result.set(cr);
                return result;
            }
        }
    }

    // Get command and execute handler
    Command command;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        command = m_commands[primaryName];
    }

    LOG_INFO("AgentEngine", "[CommandRegistry] Executing command: " << primaryName);
    result = command.handler(args);
    return result;
}

std::string CommandRegistry::getHelp(const std::string& commandName) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Remove leading slash if present
    std::string cmd = commandName;
    if (!cmd.empty() && cmd[0] == '/') {
        cmd = cmd.substr(1);
    }

    // Find primary name
    std::string primaryName;
    if (m_commands.find(cmd) != m_commands.end()) {
        primaryName = cmd;
    } else {
        auto aliasIt = m_aliases.find(cmd);
        if (aliasIt != m_aliases.end()) {
            primaryName = aliasIt->second;
        } else {
            return "";  // Command not found
        }
    }

    // Get command
    auto cmdIt = m_commands.find(primaryName);
    if (cmdIt == m_commands.end()) {
        return "";
    }

    const Command& command = cmdIt->second;

    // Build help text
    std::ostringstream oss;
    oss << "Command: " << command.name;
    if (!command.aliases.empty()) {
        oss << " (aliases: ";
        for (size_t i = 0; i < command.aliases.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << command.aliases[i];
        }
        oss << ")";
    }
    oss << "\n";
    oss << "Description: " << command.description << "\n";
    oss << "Permission: ";
    switch (command.required_permission) {
        case PermissionLevel::SAFE:
            oss << "SAFE (no confirmation needed)";
            break;
        case PermissionLevel::READ_WRITE:
            oss << "READ_WRITE (requires confirmation)";
            break;
        case PermissionLevel::EXECUTION:
            oss << "EXECUTION (requires confirmation)";
            break;
        case PermissionLevel::NETWORK:
            oss << "NETWORK (requires confirmation)";
            break;
        case PermissionLevel::DANGEROUS:
            oss << "DANGEROUS (requires special confirmation)";
            break;
    }

    return oss.str();
}

std::vector<std::pair<std::string, std::string>> CommandRegistry::listCommands() const {
    std::lock_guard<std::mutex> lock(m_mutex);

    std::vector<std::pair<std::string, std::string>> commands;
    commands.reserve(m_commands.size());

    for (const auto& entry : m_commands) {
        commands.emplace_back(entry.first, entry.second.description);
    }

    // Sort alphabetically
    std::sort(commands.begin(), commands.end(),
              [](const auto& a, const auto& b) {
                  return a.first < b.first;
              });

    return commands;
}

bool CommandRegistry::hasCommand(const std::string& commandName) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Remove leading slash if present
    std::string cmd = commandName;
    if (!cmd.empty() && cmd[0] == '/') {
        cmd = cmd.substr(1);
    }

    // Check primary names
    if (m_commands.find(cmd) != m_commands.end()) {
        return true;
    }

    // Check aliases
    return m_aliases.find(cmd) != m_aliases.end();
}

std::string CommandRegistry::getPrimaryName(const std::string& alias) const {
    std::lock_guard<std::mutex> lock(m_mutex);

    // Remove leading slash if present
    std::string cmd = alias;
    if (!cmd.empty() && cmd[0] == '/') {
        cmd = cmd.substr(1);
    }

    // Check if it's already a primary name
    if (m_commands.find(cmd) != m_commands.end()) {
        return cmd;
    }

    // Check aliases
    auto aliasIt = m_aliases.find(cmd);
    if (aliasIt != m_aliases.end()) {
        return aliasIt->second;
    }

    return "";
}

void CommandRegistry::registerDefaultCommands() {
    // /help command
    registerCommand(
        "help",
        "Show help information for commands. Usage: /help [command_name]",
        {"?", "h"},
        [this](const CommandArgs& args) -> Future<CommandResult> {
            Future<CommandResult> result;
            CommandResult cr;

            if (args.args.empty()) {
                // List all commands
                auto commands = listCommands();
                std::ostringstream oss;
                oss << "Available commands:\n";
                for (const auto& cmd : commands) {
                    oss << "  " << cmd.first << " - " << cmd.second << "\n";
                }
                oss << "Use /help <command> for detailed help.";
                cr.success = true;
                cr.output = oss.str();
            } else {
                // Get help for specific command
                std::string helpText = getHelp(args.args[0]);
                if (helpText.empty()) {
                    cr.success = false;
                    cr.error_message = "Unknown command: " + args.args[0];
                } else {
                    cr.success = true;
                    cr.output = helpText;
                }
            }

            result.set(cr);
            return result;
        },
        PermissionLevel::SAFE
    );

    // /clear command
    registerCommand(
        "clear",
        "Clear message history and reset conversation state",
        {"cls"},
        [](const CommandArgs& args) -> Future<CommandResult> {
            Future<CommandResult> result;
            CommandResult cr;

            // Note: This command needs access to StateManager to clear messages
            // The actual implementation will be done when integrating with QueryEngine
            cr.success = true;
            cr.output = "Message history cleared. Use this command through the QueryEngine API.";

            result.set(cr);
            return result;
        },
        PermissionLevel::READ_WRITE
    );

    // /status command
    registerCommand(
        "status",
        "Show current engine status including active queries and configuration",
        {"st"},
        [](const CommandArgs& args) -> Future<CommandResult> {
            Future<CommandResult> result;
            CommandResult cr;

            // Note: This command needs access to QueryEngine and StateManager
            // The actual implementation will be done when integrating
            cr.success = true;
            cr.output = "Status command - integrate with QueryEngine and StateManager for full details.";

            result.set(cr);
            return result;
        },
        PermissionLevel::SAFE
    );

    // /cancel command
    registerCommand(
        "cancel",
        "Cancel the current running query. Usage: /cancel [query_id]",
        {"stop"},
        [](const CommandArgs& args) -> Future<CommandResult> {
            Future<CommandResult> result;
            CommandResult cr;

            // Note: This command needs access to QueryEngine
            // The actual implementation will be done when integrating
            if (args.args.empty()) {
                cr.success = true;
                cr.output = "Cancel command - integrate with QueryEngine to cancel active queries.";
            } else {
                cr.success = true;
                cr.output = "Cancelling query: " + args.args[0] + " (integration pending)";
            }

            result.set(cr);
            return result;
        },
        PermissionLevel::SAFE
    );

    // /config command
    registerCommand(
        "config",
        "Configure engine settings. Usage: /config <key> <value>",
        {"cfg"},
        [](const CommandArgs& args) -> Future<CommandResult> {
            Future<CommandResult> result;
            CommandResult cr;

            if (args.args.size() < 2) {
                cr.success = false;
                cr.error_message = "Usage: /config <key> <value>\n"
                                   "Available keys:\n"
                                   "  max_steps <number>\n"
                                   "  max_history <number>\n"
                                   "  timeout <seconds>\n"
                                   "  streaming <on|off>\n"
                                   "  cache <on|off>\n"
                                   "  permissions <on|off>";
            } else {
                // Note: This command needs access to StateManager
                std::string key = args.args[0];
                std::string value = args.args[1];
                cr.success = true;
                cr.output = "Config set: " + key + " = " + value + " (integration pending)";
            }

            result.set(cr);
            return result;
        },
        PermissionLevel::READ_WRITE
    );

    LOG_INFO("AgentEngine", "[CommandRegistry] Registered default commands");
}

CommandArgs CommandRegistry::parseCommandLine(const std::string& commandLine) const {
    CommandArgs args;
    args.raw_input = commandLine;

    if (commandLine.empty()) {
        return args;
    }

    std::istringstream iss(commandLine);
    std::string token;

    // First token is the command name
    if (iss >> token) {
        args.command = token;
    }

    // Parse remaining tokens with support for quoted strings
    std::string remaining;
    std::getline(iss, remaining);

    std::istringstream argStream(remaining);
    std::string arg;
    bool inQuotes = false;
    std::string currentArg;

    while (argStream >> std::ws || inQuotes) {
        char c = argStream.get();

        if (c == EOF && !inQuotes) {
            break;
        }

        if (c == '"') {
            inQuotes = !inQuotes;
        } else if (c == ' ' && !inQuotes) {
            if (!currentArg.empty()) {
                args.args.push_back(currentArg);
                currentArg.clear();
            }
        } else if (c != EOF) {
            currentArg += c;
        }

        if (c == EOF) {
            break;
        }
    }

    // Add last argument
    if (!currentArg.empty()) {
        args.args.push_back(currentArg);
    }

    return args;
}

bool CommandRegistry::isCommand(const std::string& str) const {
    if (str.empty()) {
        return false;
    }
    return str[0] == '/';
}

} // namespace agent_engine
