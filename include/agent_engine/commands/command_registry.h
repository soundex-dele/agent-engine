#ifndef AGENT_ENGINE_COMMANDS_COMMAND_REGISTRY_H
#define AGENT_ENGINE_COMMANDS_COMMAND_REGISTRY_H

#include "agent_engine/core/types.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <memory>
#include <mutex>

namespace agent_engine {

/**
 * @brief Command handler function signature
 *
 * @param args Command arguments
 * @return Future<CommandResult> Async result
 */
using CommandHandler = std::function<Future<CommandResult>(const CommandArgs&)>;

/**
 * @brief Command definition
 */
struct Command {
    std::string name;                          // Primary command name
    std::string description;                   // Command description
    std::vector<std::string> aliases;          // Alternative names
    CommandHandler handler;                    // Command handler function
    PermissionLevel required_permission;       // Required permission level

    Command() = default;
    Command(std::string n, std::string d, std::vector<std::string> a,
            CommandHandler h, PermissionLevel p)
        : name(std::move(n)), description(std::move(d)), aliases(std::move(a)),
          handler(std::move(h)), required_permission(p) {}
};

/**
 * @brief Registry for managing and executing commands
 *
 * Provides thread-safe command registration, execution, and help system.
 * Commands can have multiple aliases and require specific permission levels.
 */
class CommandRegistry {
public:
    /**
     * @brief Constructor - registers default commands
     */
    CommandRegistry();

    /**
     * @brief Destructor
     */
    ~CommandRegistry() = default;

    // Disable copy and move
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;
    CommandRegistry(CommandRegistry&&) = delete;
    CommandRegistry& operator=(CommandRegistry&&) = delete;

    /**
     * @brief Register a new command
     * @param command Command to register
     * @return true if registered successfully, false if command already exists
     */
    bool registerCommand(const Command& command);

    /**
     * @brief Register a new command (convenience overload)
     * @param name Command name
     * @param description Command description
     * @param aliases Command aliases
     * @param handler Command handler
     * @param required_permission Required permission level
     * @return true if registered successfully
     */
    bool registerCommand(
        const std::string& name,
        const std::string& description,
        const std::vector<std::string>& aliases,
        CommandHandler handler,
        PermissionLevel required_permission = PermissionLevel::SAFE
    );

    /**
     * @brief Execute a command from a command line string
     * @param command_line Full command line (e.g., "/help verbose")
     * @return Future<CommandResult> Async result
     */
    Future<CommandResult> execute(const std::string& commandLine);

    /**
     * @brief Execute a command with parsed arguments
     * @param args Parsed command arguments
     * @return Future<CommandResult> Async result
     */
    Future<CommandResult> execute(const CommandArgs& args);

    /**
     * @brief Get help text for a command
     * @param command_name Command name or alias
     * @return Help text, or empty string if command not found
     */
    std::string getHelp(const std::string& commandName) const;

    /**
     * @brief List all registered commands (excluding aliases)
     * @return Vector of command names and descriptions
     */
    std::vector<std::pair<std::string, std::string>> listCommands() const;

    /**
     * @brief Check if a command exists
     * @param command_name Command name or alias
     * @return true if command exists
     */
    bool hasCommand(const std::string& commandName) const;

    /**
     * @brief Get the primary command name for an alias
     * @param alias Alias or command name
     * @return Primary command name, or empty string if not found
     */
    std::string getPrimaryName(const std::string& alias) const;

private:
    /**
     * @brief Register default commands
     */
    void registerDefaultCommands();

    /**
     * @brief Parse command line into command name and arguments
     * @param command_line Raw command line string
     * @return Parsed command arguments
     */
    CommandArgs parseCommandLine(const std::string& commandLine) const;

    /**
     * @brief Check if a string starts with a command prefix
     * @param str String to check
     * @return true if starts with / or other command prefix
     */
    bool isCommand(const std::string& str) const;

    // Member variables
    std::unordered_map<std::string, Command> m_commands;  // name -> Command
    std::unordered_map<std::string, std::string> m_aliases;  // alias -> primary name
    mutable std::mutex m_mutex;  // Protects m_commands and m_aliases
};

} // namespace agent_engine

#endif // AGENT_ENGINE_COMMANDS_COMMAND_REGISTRY_H
