// Unit tests for SSEParser (B2).
//
// Before the fix, SSEParser built a fresh SSEEvent per line and dispatched on
// the "data:" line, so the "event:" type set on the preceding line was lost:
// every event_type branch was dead, the state machine never advanced, and the
// callback never fired. It also conflated the delta "type" with the content
// block "type", so even after dispatch, text/tool input was never accumulated.
//
// These tests pin a realistic Anthropic stream: ordered event dispatch,
// accumulated text, assembled tool-call arguments from partial-JSON fragments,
// usage/stop_reason, and incremental (chunked) feeding matching a single feed.

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "agent_engine/llm/sse_parser.h"

namespace agent_engine {
namespace {

// A realistic Anthropic streaming body: a text block ("Hello, world") split
// across two deltas, then a tool_use block whose arguments stream as two
// partial-JSON fragments, then usage/stop. Each event is properly framed with
// `event:`/`data:` lines and terminated by a blank line.
const char* kStream =
    R"SSE(event: message_start
data: {"type":"message_start","message":{"id":"msg_1","type":"message","role":"assistant","model":"claude-sonnet-4","content":[],"stop_reason":null,"usage":{"input_tokens":10,"output_tokens":0}}}

event: content_block_start
data: {"type":"content_block_start","index":0,"content_block":{"type":"text","text":""}}

event: content_block_delta
data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Hello"}}

event: content_block_delta
data: {"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":", world"}}

event: content_block_stop
data: {"type":"content_block_stop","index":0}

event: content_block_start
data: {"type":"content_block_start","index":1,"content_block":{"type":"tool_use","id":"toolu_1","name":"get_weather","input":{}}}

event: content_block_delta
data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"{\"city\":"}}

event: content_block_delta
data: {"type":"content_block_delta","index":1,"delta":{"type":"input_json_delta","partial_json":"\"SF\"}"}}

event: content_block_stop
data: {"type":"content_block_stop","index":1}

event: message_delta
data: {"type":"message_delta","delta":{"stop_reason":"tool_use"},"usage":{"output_tokens":42}}

event: message_stop
data: {"type":"message_stop"}

)SSE";

void collect(SSEParser& parser, const std::string& body,
             std::vector<std::string>& types) {
    parser.parse(body, [&types](const SSEEvent& event, StreamState&) {
        types.push_back(event.event_type);
    });
}

TEST(SSEParserTest, ParsesAnthropicStreamIntoOrderedEventsAndState) {
    SSEParser parser;
    std::vector<std::string> types;
    collect(parser, kStream, types);

    const std::vector<std::string> expected = {
        "message_start",
        "content_block_start", "content_block_delta", "content_block_delta",
        "content_block_stop",
        "content_block_start", "content_block_delta", "content_block_delta",
        "content_block_stop",
        "message_delta", "message_stop",
    };
    EXPECT_EQ(types, expected)
        << "every event_type branch was dead before the fix";

    const auto& state = parser.getState();
    EXPECT_EQ(state.accumulated_text, "Hello, world");
    EXPECT_EQ(state.message_id, "msg_1");
    EXPECT_EQ(state.model, "claude-sonnet-4");
    EXPECT_EQ(state.prompt_tokens, 10);
    EXPECT_EQ(state.completion_tokens, 42);
    EXPECT_EQ(state.stop_reason, "tool_use");
    EXPECT_TRUE(state.message_started);
    EXPECT_TRUE(state.message_done);

    ASSERT_EQ(state.tool_calls.size(), 1u);
    EXPECT_EQ(state.tool_calls[0].value("tool_name", ""), "get_weather");
    EXPECT_EQ(state.tool_calls[0].value("tool_use_id", ""), "toolu_1");
    ASSERT_TRUE(state.tool_calls[0].contains("tool_input"));
    EXPECT_EQ(state.tool_calls[0]["tool_input"].value("city", ""), "SF");
}

TEST(SSEParserTest, IncrementalFeedingMatchesSingleFeed) {
    // Feed the same body in arbitrary 7-byte chunks. The buffered line/pending
    // event logic must produce the same events and state as a single parse().
    const std::string body(kStream);

    SSEParser single;
    std::vector<std::string> singleTypes;
    collect(single, body, singleTypes);

    SSEParser incr;
    std::vector<std::string> incrTypes;
    for (std::size_t i = 0; i < body.size(); i += 7) {
        collect(incr, body.substr(i, 7), incrTypes);
    }

    EXPECT_EQ(incrTypes, singleTypes);
    EXPECT_EQ(incr.getState().accumulated_text, single.getState().accumulated_text);
    EXPECT_EQ(incr.getState().tool_calls.size(), single.getState().tool_calls.size());
    EXPECT_EQ(incr.getState().stop_reason, single.getState().stop_reason);
}

TEST(SSEParserTest, ResetClearsStateBetweenStreams) {
    SSEParser parser;
    std::vector<std::string> first;
    collect(parser, kStream, first);
    ASSERT_FALSE(first.empty());
    ASSERT_FALSE(parser.getState().accumulated_text.empty());

    parser.reset();
    EXPECT_TRUE(parser.getState().accumulated_text.empty());
    EXPECT_TRUE(parser.getState().tool_calls.empty());

    // The parser is reusable after reset.
    std::vector<std::string> second;
    collect(parser, kStream, second);
    EXPECT_EQ(second, first);
    EXPECT_EQ(parser.getState().accumulated_text, "Hello, world");
}

}  // namespace
}  // namespace agent_engine
