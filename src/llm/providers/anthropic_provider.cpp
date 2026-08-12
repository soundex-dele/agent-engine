#include "agent_engine/llm/providers/anthropic_provider.h"
#include "agent_engine/llm/sse_parser.h"
#include "utils/logger.h"

#include <nlohmann/json.hpp>
#include <sstream>
#include <cstring>
#include <algorithm>

namespace agent_engine {

namespace {

thread_local const LLMProvider::RequestContext* activeRequestContext = nullptr;

class RequestContextScope {
public:
    explicit RequestContextScope(const LLMProvider::RequestContext& context)
        : previous_(activeRequestContext) {
        activeRequestContext = &context;
    }
    ~RequestContextScope() { activeRequestContext = previous_; }

private:
    const LLMProvider::RequestContext* previous_;
};

}  // namespace



// ============================================================================
// AnthropicProvider Implementation
// ============================================================================

AnthropicProvider::AnthropicProvider(const Config& config,
                                     std::shared_ptr<IHttpClient> http)
    : m_config(config),
      m_http(http ? std::move(http) : std::make_shared<CurlHttpClient>()) {
    // Set default values if not provided
    if (m_config.base_url.empty()) {
        m_config.base_url = "https://api.anthropic.com/v1/messages";
    }
    if (m_config.model.empty()) {
        m_config.model = getDefaultModel();
    }
}

AnthropicProvider::~AnthropicProvider() = default;

void AnthropicProvider::updateConfig(const Config& config) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_config = config;
    LOG_INFO("AgentEngine", "[AnthropicProvider] Config updated - base_url: " << m_config.base_url << ", model: " << m_config.model);
}

LLMProvider::Response AnthropicProvider::chat(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_INFO("AgentEngine", "[AnthropicProvider] chat() called - using base_url: " << m_config.base_url << ", model: " << m_config.model);

    LLMProvider::Response response;

    try {
        // Build request body
        std::string requestBody = buildRequestBody(messages, system, tools);

        // Make HTTP request
        HttpResponse httpResponse = makeHttpRequest(m_config.base_url, requestBody);

        if (!httpResponse.success) {
            response.success = false;
            response.error_message = httpResponse.error_message;
            return response;
        }

        if (httpResponse.status_code != 200) {
            response.success = false;
            response.error_message = "HTTP " + std::to_string(httpResponse.status_code) + ": " + httpResponse.body;
            return response;
        }

        // Parse response
        response = parseResponse(httpResponse.body);
        response.model = m_config.model;

    } catch (const std::exception& e) {
        response.success = false;
        response.error_message = std::string("Exception: ") + e.what();
    }

    return response;
}

LLMProvider::Response AnthropicProvider::chatWithContext(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    RequestContextScope scope(context);
    return chat(messages, system, tools);
}

LLMProvider::Response AnthropicProvider::chatWithSystemBlocks(
    const std::vector<Message>& messages,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools
) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_INFO("AgentEngine", "[AnthropicProvider] chatWithSystemBlocks() called - using base_url: " << m_config.base_url << ", model: " << m_config.model);
    LOG_INFO("AgentEngine", "[AnthropicProvider] System blocks count: " << systemBlocks.size());

    LLMProvider::Response response;

    try {
        // Build request body with system blocks
        std::string requestBody = buildRequestBodyWithSystemBlocks(messages, systemBlocks, tools);

        // Make HTTP request
        HttpResponse httpResponse = makeHttpRequest(m_config.base_url, requestBody);

        if (!httpResponse.success) {
            response.success = false;
            response.error_message = httpResponse.error_message;
            return response;
        }

        if (httpResponse.status_code != 200) {
            response.success = false;
            response.error_message = "HTTP " + std::to_string(httpResponse.status_code) + ": " + httpResponse.body;
            return response;
        }

        // Parse response
        response = parseResponse(httpResponse.body);
        response.model = m_config.model;

    } catch (const std::exception& e) {
        response.success = false;
        response.error_message = std::string("Exception: ") + e.what();
    }

    return response;
}

LLMProvider::Response AnthropicProvider::chatWithSystemBlocksAndContext(
    const std::vector<Message>& messages,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    RequestContextScope scope(context);
    return chatWithSystemBlocks(messages, systemBlocks, tools);
}

LLMProvider::Response AnthropicProvider::chatStream(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_INFO("AgentEngine", "[AnthropicProvider] chatStream() called - using base_url: " << m_config.base_url << ", model: " << m_config.model);

    LLMProvider::Response response;

    try {
        // Build request body with stream enabled
        std::string requestBody = buildRequestBody(messages, system, tools);

        // Enable streaming in request
        auto requestJson = nlohmann::json::parse(requestBody);
        requestJson["stream"] = true;
        requestBody = requestJson.dump();

        // Create streaming context
        auto streaming_ctx = std::make_shared<SSEStreamingContext>();
        streaming_ctx->user_callback = callback;

        // Make HTTP request with streaming
        HttpResponse httpResponse = makeHttpRequestStream(
            m_config.base_url,
            requestBody,
            streaming_ctx
        );

        if (!httpResponse.success) {
            response.success = false;
            response.error_message = httpResponse.error_message;

            // Send error chunk
            if (callback) {
                StreamChunk errorChunk;
                errorChunk.success = false;
                errorChunk.error_message = response.error_message;
                errorChunk.is_done = true;
                callback(errorChunk);
            }
            return response;
        }

        if (httpResponse.status_code != 200) {
            response.success = false;
            response.error_message = "HTTP " + std::to_string(httpResponse.status_code);

            // Send error chunk
            if (callback) {
                StreamChunk errorChunk;
                errorChunk.success = false;
                errorChunk.error_message = response.error_message;
                errorChunk.is_done = true;
                callback(errorChunk);
            }
            return response;
        }

        // Build response from streaming context
        {
            std::lock_guard<std::mutex> streamLock(streaming_ctx->mutex);

            if (streaming_ctx->has_error) {
                response.success = false;
                response.error_message = streaming_ctx->error_message;

                if (callback) {
                    StreamChunk errorChunk;
                    errorChunk.success = false;
                    errorChunk.error_message = response.error_message;
                    errorChunk.is_done = true;
                    callback(errorChunk);
                }
                return response;
            }

            response.content = streaming_ctx->accumulated_content;
            response.tool_calls = streaming_ctx->accumulated_tool_calls;
            response.finish_reason = streaming_ctx->current_stop_reason;
            response.token_usage = streaming_ctx->token_usage;
            response.model = m_config.model;
            response.success = true;

            // Send final chunk
            if (callback) {
                StreamChunk finalChunk;
                finalChunk.content = response.content;
                finalChunk.model = response.model;
                finalChunk.finish_reason = response.finish_reason;
                finalChunk.token_usage = response.token_usage;
                finalChunk.is_done = true;
                finalChunk.success = true;
                callback(finalChunk);
            }
        }

    } catch (const std::exception& e) {
        response.success = false;
        response.error_message = std::string("Exception: ") + e.what();

        if (callback) {
            StreamChunk errorChunk;
            errorChunk.success = false;
            errorChunk.error_message = response.error_message;
            errorChunk.is_done = true;
            callback(errorChunk);
        }
    }

    return response;
}

LLMProvider::Response AnthropicProvider::chatStreamWithContext(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    RequestContextScope scope(context);
    return chatStream(
        messages, std::move(callback), system, tools);
}

LLMProvider::Response AnthropicProvider::chatStreamWithSystemBlocks(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools
) {
    std::lock_guard<std::mutex> lock(m_mutex);

    LOG_INFO("AgentEngine", "[AnthropicProvider] chatStreamWithSystemBlocks() called - using base_url: " << m_config.base_url << ", model: " << m_config.model);
    LOG_INFO("AgentEngine", "[AnthropicProvider] System blocks count: " << systemBlocks.size());

    LLMProvider::Response response;

    try {
        // Build request body with stream enabled
        std::string requestBody = buildRequestBodyWithSystemBlocks(messages, systemBlocks, tools);

        // Enable streaming in request
        auto requestJson = nlohmann::json::parse(requestBody);
        requestJson["stream"] = true;
        requestBody = requestJson.dump();

        // Create streaming context
        auto streaming_ctx = std::make_shared<SSEStreamingContext>();
        streaming_ctx->user_callback = callback;

        // Make HTTP request with streaming
        HttpResponse httpResponse = makeHttpRequestStream(
            m_config.base_url,
            requestBody,
            streaming_ctx
        );

        if (!httpResponse.success) {
            response.success = false;
            response.error_message = httpResponse.error_message;

            // Send error chunk
            if (callback) {
                StreamChunk errorChunk;
                errorChunk.success = false;
                errorChunk.error_message = response.error_message;
                errorChunk.is_done = true;
                callback(errorChunk);
            }
            return response;
        }

        if (httpResponse.status_code != 200) {
            response.success = false;
            response.error_message = "HTTP " + std::to_string(httpResponse.status_code);

            // Send error chunk
            if (callback) {
                StreamChunk errorChunk;
                errorChunk.success = false;
                errorChunk.error_message = response.error_message;
                errorChunk.is_done = true;
                callback(errorChunk);
            }
            return response;
        }

        // Build response from streaming context
        {
            std::lock_guard<std::mutex> streamLock(streaming_ctx->mutex);

            if (streaming_ctx->has_error) {
                response.success = false;
                response.error_message = streaming_ctx->error_message;

                if (callback) {
                    StreamChunk errorChunk;
                    errorChunk.success = false;
                    errorChunk.error_message = response.error_message;
                    errorChunk.is_done = true;
                    callback(errorChunk);
                }
                return response;
            }

            response.content = streaming_ctx->accumulated_content;
            response.tool_calls = streaming_ctx->accumulated_tool_calls;
            response.finish_reason = streaming_ctx->current_stop_reason;
            response.token_usage = streaming_ctx->token_usage;
            response.model = m_config.model;
            response.success = true;

            // Send final chunk
            if (callback) {
                StreamChunk finalChunk;
                finalChunk.content = response.content;
                finalChunk.model = response.model;
                finalChunk.finish_reason = response.finish_reason;
                finalChunk.token_usage = response.token_usage;
                finalChunk.is_done = true;
                finalChunk.success = true;
                callback(finalChunk);
            }
        }

    } catch (const std::exception& e) {
        response.success = false;
        response.error_message = std::string("Exception: ") + e.what();

        if (callback) {
            StreamChunk errorChunk;
            errorChunk.success = false;
            errorChunk.error_message = response.error_message;
            errorChunk.is_done = true;
            callback(errorChunk);
        }
    }

    return response;
}

LLMProvider::Response AnthropicProvider::chatStreamWithSystemBlocksAndContext(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    RequestContextScope scope(context);
    return chatStreamWithSystemBlocks(
        messages, std::move(callback), systemBlocks, tools);
}

bool AnthropicProvider::healthCheck() {
    try {
        // Simple health check with minimal request
        nlohmann::json testRequest;
        testRequest["model"] = m_config.model;
        testRequest["max_tokens"] = 10;
        testRequest["messages"] = nlohmann::json::array({
            {{"role", "user"}, {"content", "Hi"}}
        });

        std::string testBody = testRequest.dump();

        HttpResponse httpResponse = makeHttpRequest(m_config.base_url, testBody);
        return httpResponse.success && httpResponse.status_code == 200;

    } catch (...) {
        return false;
    }
}

std::string AnthropicProvider::buildRequestBody(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools
) {
    nlohmann::json request;

    request["model"] = m_config.model;
    request["max_tokens"] = m_config.max_tokens;
    request["temperature"] = m_config.temperature;

    if (!system.empty()) {
        request["system"] = system;
    }

    // Convert messages to Anthropic format
    request["messages"] = convertMessagesToAnthropicFormat(messages, system);

    // Add tools if provided
    if (!tools.empty()) {
        nlohmann::json toolsArray = nlohmann::json::array();

        for (const auto& toolDef : tools) {
            try {
                // Convert to Anthropic tool format using struct fields
                nlohmann::json anthropicTool = {
                    {"name", toolDef.name},
                    {"description", toolDef.description},
                    {"input_schema", toolDef.input_schema}
                };

                toolsArray.push_back(anthropicTool);
            } catch (const nlohmann::json::exception& e) {
                // Skip invalid tool definitions
                continue;
            }
        }

        if (!toolsArray.empty()) {
            request["tools"] = toolsArray;
        }
    }
    return request.dump();
}

LLMProvider::Response AnthropicProvider::parseResponse(const std::string& responseBody) {
    LLMProvider::Response response;

    try {
        nlohmann::json jsonResponse = nlohmann::json::parse(responseBody);

        // Check for error
        if (jsonResponse.contains("error")) {
            response.success = false;
            response.error_message = jsonResponse["error"]["message"].get<std::string>();
            return response;
        }

        // Extract content (may contain both text and tool_use blocks)
        if (jsonResponse.contains("content") && jsonResponse["content"].is_array()) {
            auto& content_blocks = jsonResponse["content"];

            // Build text content and extract tool calls
            std::string textContent;
            std::string thinkingContent;
            for (const auto& block : content_blocks) {
                if (block.contains("type")) {
                    std::string blockType = block["type"].get<std::string>();

                    if (blockType == "text" && block.contains("text")) {
                        // Append text content
                        if (!textContent.empty()) {
                            textContent += "\n";
                        }
                        textContent += block["text"].get<std::string>();
                    }
                    else if (blockType == "thinking" && block.contains("thinking")) {
                        // Extract thinking content separately
                        if (!thinkingContent.empty()) {
                            thinkingContent += "\n";
                        }
                        thinkingContent += block["thinking"].get<std::string>();
                    }
                    else if (blockType == "tool_use") {
                        // Extract tool call information
                        ToolCall tool_call;
                        tool_call.tool_name = block.value("name", "");
                        tool_call.tool_call_id = block.value("id", "");

                        // Parse input parameters
                        if (block.contains("input")) {
                            tool_call.tool_input = block["input"].dump();
                        }

                        response.tool_calls.push_back(tool_call);
                    }
                }
            }

            response.content = textContent;
            response.thinking = thinkingContent;
        }

        // Extract token usage
        if (jsonResponse.contains("usage")) {
            auto& usage = jsonResponse["usage"];
            response.token_usage.prompt_tokens = usage.value("input_tokens", 0);
            response.token_usage.completion_tokens = usage.value("output_tokens", 0);
            response.token_usage.total_tokens =
                response.token_usage.prompt_tokens + response.token_usage.completion_tokens;
        }

        // Extract stop reason
        if (jsonResponse.contains("stop_reason")) {
            response.finish_reason = jsonResponse["stop_reason"].get<std::string>();
        }

        response.success = true;

    } catch (const nlohmann::json::exception& e) {
        response.success = false;
        response.error_message = std::string("JSON parse error: ") + e.what();
    }

    return response;
}

AnthropicProvider::HttpResponse AnthropicProvider::makeHttpRequest(
    const std::string& url,
    const std::string& jsonBody
) {
    HttpResponse response;

    HttpRequest req;
    req.url = url;
    req.headers = {{"Content-Type", "application/json"},
                   {"x-api-key", m_config.api_key},
                   {"anthropic-version", m_config.api_version}};
    for (const auto& [key, value] : m_config.extra_headers) {
        req.headers[key] = value;
    }
    req.body = jsonBody;
    req.timeoutMs = m_config.timeout_seconds * 1000;
    if (activeRequestContext != nullptr) {
        req.isCancelled = activeRequestContext->is_cancelled;
    }

    LOG_INFO("AgentEngine", "[AnthropicProvider] Request URL: " << url);
    LOG_INFO("AgentEngine", "[AnthropicProvider] Request JSON: " << jsonBody);

    auto result = m_http->post(req);
    if (!result.ok()) {
        response.error_message = result.error().message;
        return response;
    }
    const auto& resp = result.value();
    response.success = true;
    response.status_code = resp.status;
    response.body = resp.body;

    LOG_INFO("AgentEngine", "[AnthropicProvider] Response Status: " << response.status_code);
    LOG_INFO("AgentEngine", "[AnthropicProvider] Response JSON: " << response.body);

    return response;
}

AnthropicProvider::HttpResponse AnthropicProvider::makeHttpRequestStream(
    const std::string& url,
    const std::string& jsonBody,
    std::shared_ptr<SSEStreamingContext> streaming_ctx
) {
    HttpResponse response;

    HttpRequest req;
    req.url = url;
    req.headers = {{"Content-Type", "application/json"},
                   {"x-api-key", m_config.api_key},
                   {"anthropic-version", m_config.api_version}};
    for (const auto& [key, value] : m_config.extra_headers) {
        req.headers[key] = value;
    }
    req.body = jsonBody;
    req.timeoutMs = m_config.timeout_seconds * 1000;
    if (activeRequestContext != nullptr) {
        req.isCancelled = activeRequestContext->is_cancelled;
    }

    LOG_INFO("AgentEngine", "[AnthropicProvider] Config base_url: " << m_config.base_url);
    LOG_INFO("AgentEngine", "[AnthropicProvider] Stream Request URL: " << url);
    LOG_INFO("AgentEngine", "[AnthropicProvider] Stream Request JSON: " << jsonBody);

    auto result = m_http->post(req);
    if (!result.ok()) {
        response.error_message = result.error().message;
        return response;
    }
    const auto& resp = result.value();
    response.success = true;
    response.status_code = resp.status;
    response.body = resp.body;

    LOG_INFO("AgentEngine", "[AnthropicProvider] Stream Response Status: " << response.status_code);

    // IHttpClient::post is non-streaming; parse the full SSE body through the
    // SSEParser so the streaming_ctx accumulates content/tool_calls and the
    // user_callback fires for content_block_delta / message_stop events, just
    // as the former incremental curl write callback did.
    if (streaming_ctx && response.status_code == 200 && !response.body.empty()) {
        streaming_ctx->parser.parse(response.body,
            [&ctx = *streaming_ctx](const SSEEvent& event, StreamState& state) {
                std::lock_guard<std::mutex> lock(ctx.mutex);

                if (event.event_type == "parse_error") {
                    ctx.has_error = true;
                    ctx.error_message = event.data;
                    return;
                }

                if (event.event_type == "error") {
                    ctx.has_error = true;
                    try {
                        auto errorJson = nlohmann::json::parse(event.data);
                        ctx.error_message = errorJson.value("message", "Unknown error");
                    } catch (...) {
                        ctx.error_message = event.data;
                    }
                    return;
                }

                if (event.event_type == "content_block_delta") {
                    if (!ctx.user_callback) {
                        return;
                    }
                    LLMProvider::StreamChunk chunk;
                    chunk.content = state.accumulated_text;
                    chunk.model = state.model;
                    chunk.is_done = false;
                    chunk.success = true;
                    ctx.user_callback(chunk);
                }

                if (event.event_type == "message_stop") {
                    ctx.accumulated_content = state.accumulated_text;
                    ctx.current_stop_reason = state.stop_reason;
                    ctx.token_usage.prompt_tokens = state.prompt_tokens;
                    ctx.token_usage.completion_tokens = state.completion_tokens;
                    ctx.token_usage.total_tokens =
                        state.prompt_tokens + state.completion_tokens;

                    for (const auto& toolJson : state.tool_calls) {
                        ToolCall tool_call;
                        tool_call.tool_name = toolJson.value("tool_name", "");
                        tool_call.tool_call_id = toolJson.value("tool_use_id", "");
                        if (toolJson.contains("tool_input")) {
                            tool_call.tool_input = toolJson["tool_input"].dump();
                        }
                        ctx.accumulated_tool_calls.push_back(tool_call);
                    }
                }
            });
    }

    return response;
}

nlohmann::json AnthropicProvider::convertMessagesToAnthropicFormat(
    const std::vector<Message>& messages,
    const std::string& system
) {
    nlohmann::json anthropicMessages = nlohmann::json::array();

    for (const auto& msg : messages) {
        nlohmann::json anthropicMsg;

        // Convert role
        switch (msg.role) {
            case MessageRole::USER:
                anthropicMsg["role"] = "user";
                break;
            case MessageRole::ASSISTANT:
                anthropicMsg["role"] = "assistant";
                break;
            case MessageRole::TOOL:
                // Tool responses in Anthropic format need special handling
                anthropicMsg["role"] = "user";
                anthropicMsg["content"] = nlohmann::json::array({
                    {
                        {"type", "tool_result"},
                        {"tool_use_id", msg.tool_call_id},
                        {"content", msg.content}
                    }
                });
                anthropicMessages.push_back(anthropicMsg);
                continue;
            case MessageRole::SYSTEM:
                // System messages are handled separately in Anthropic API
                continue;
        }

        // Convert content
        if (!msg.tool_name.empty()) {
            // Tool call
            anthropicMsg["content"] = nlohmann::json::array({
                {
                    {"type", "tool_use"},
                    {"id", msg.tool_call_id},
                    {"name", msg.tool_name},
                    {"input", nlohmann::json::parse(msg.tool_input)}
                }
            });
        } else {
            // Regular text content
            anthropicMsg["content"] = msg.content;
        }

        anthropicMessages.push_back(anthropicMsg);
    }

    return anthropicMessages;
}

// ============================================================================
// Cache Control Support - Following Claude Code pattern
// ============================================================================

std::string AnthropicProvider::buildRequestBodyWithSystemBlocks(
    const std::vector<Message>& messages,
    const std::vector<SystemPromptBlock>& systemBlocks,
    const std::vector<ToolDefinition>& tools
) {
    nlohmann::json request;

    request["model"] = m_config.model;
    request["max_tokens"] = m_config.max_tokens;
    request["temperature"] = m_config.temperature;

    // Build system blocks array with cache control
    request["system"] = buildSystemBlocksArray(systemBlocks, m_config.enable_cache);

    // Convert messages with cache breakpoints
    request["messages"] = addCacheBreakpointsToMessages(messages, m_config.enable_cache);

    // Add tools if provided
    if (!tools.empty()) {
        nlohmann::json toolsArray = nlohmann::json::array();

        for (const auto& toolDef : tools) {
            try {
                nlohmann::json anthropicTool = {
                    {"name", toolDef.name},
                    {"description", toolDef.description},
                    {"input_schema", toolDef.input_schema}
                };

                toolsArray.push_back(anthropicTool);
            } catch (const nlohmann::json::exception& e) {
                continue;
            }
        }

        if (!toolsArray.empty()) {
            request["tools"] = toolsArray;
        }
    }

    return request.dump();
}

nlohmann::json AnthropicProvider::buildSystemBlocksArray(
    const std::vector<SystemPromptBlock>& systemBlocks,
    bool enable_prompt_caching
) {
    nlohmann::json blocksArray = nlohmann::json::array();

    for (const auto& block : systemBlocks) {
        nlohmann::json apiBlock;
        apiBlock["type"] = "text";
        apiBlock["text"] = block.text;

        // Add cache_control if enabled and block has it
        if (enable_prompt_caching && block.cache_control) {
            apiBlock["cache_control"] = block.cache_control->toJson();
        }

        blocksArray.push_back(apiBlock);
    }

    return blocksArray;
}

nlohmann::json AnthropicProvider::addCacheBreakpointsToMessages(
    const std::vector<Message>& messages,
    bool enable_prompt_caching,
    bool skip_cache_write
) {
    nlohmann::json messagesArray = nlohmann::json::array();

    // Following Claude Code's addCacheBreakpoints pattern:
    // - Add cache_control to the last message's last content block
    // - This marks the breakpoint for prompt caching

    for (size_t i = 0; i < messages.size(); ++i) {
        const auto& msg = messages[i];
        bool isLastMessage = (i == messages.size() - 1);
        bool shouldAddCache = isLastMessage && !skip_cache_write && enable_prompt_caching;

        nlohmann::json apiMsg;

        // Convert role
        switch (msg.role) {
            case MessageRole::USER:
                apiMsg["role"] = "user";
                break;
            case MessageRole::ASSISTANT:
                apiMsg["role"] = "assistant";
                break;
            case MessageRole::TOOL:
                apiMsg["role"] = "user";
                // Tool response format
                apiMsg["content"] = nlohmann::json::array({
                    {
                        {"type", "tool_result"},
                        {"tool_use_id", msg.tool_call_id},
                        {"content", msg.content}
                    }
                });
                messagesArray.push_back(apiMsg);
                continue;
            case MessageRole::SYSTEM:
                // Skip system messages in messages array (handled in system parameter)
                continue;
        }

        // Convert content
        if (!msg.tool_name.empty()) {
            // Tool call - no cache_control on tool_use blocks
            apiMsg["content"] = nlohmann::json::array({
                {
                    {"type", "tool_use"},
                    {"id", msg.tool_call_id},
                    {"name", msg.tool_name},
                    {"input", nlohmann::json::parse(msg.tool_input)}
                }
            });
        } else {
            // Regular text content - potentially with cache_control
            if (shouldAddCache) {
                // Wrap as content array with cache_control on last block
                apiMsg["content"] = nlohmann::json::array({
                    {
                        {"type", "text"},
                        {"text", msg.content},
                        {"cache_control", {{"type", "ephemeral"}}}
                    }
                });
            } else {
                apiMsg["content"] = msg.content;
            }
        }

        messagesArray.push_back(apiMsg);
    }

    return messagesArray;
}

} // namespace agent_engine
