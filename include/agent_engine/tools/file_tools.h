#ifndef AGENT_ENGINE_TOOLS_TOOLS_FILE_TOOLS_H
#define AGENT_ENGINE_TOOLS_TOOLS_FILE_TOOLS_H

#include "agent_engine/tools/tool_manager.h"
#include <string>
#include <filesystem>

namespace agent_engine {

// Tool for reading file contents
class ReadTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Read";
    static constexpr const char* TOOL_DESCRIPTION = "Read the contents of a file. Returns the file content as a string.";

    ReadTool() = default;
    ~ReadTool() override = default;

    Info getInfo() const override;
    Future<ToolResult> execute(const std::string& input_json) override;
};

// Tool for writing content to files
class WriteTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Write";
    static constexpr const char* TOOL_DESCRIPTION = "Write content to a file. Creates the file if it doesn't exist, overwrites if it does.";

    WriteTool() = default;
    ~WriteTool() override = default;

    Info getInfo() const override;
    Future<ToolResult> execute(const std::string& input_json) override;
};

// Tool for listing directory contents
class ListDirectoryTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "ListDirectory";
    static constexpr const char* TOOL_DESCRIPTION = "List the contents of a directory. Returns files and subdirectories.";

    ListDirectoryTool() = default;
    ~ListDirectoryTool() override = default;

    Info getInfo() const override;
    Future<ToolResult> execute(const std::string& input_json) override;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_TOOLS_FILE_TOOLS_H
