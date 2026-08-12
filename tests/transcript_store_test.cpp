#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "agent_engine/runtime/transcript_store.h"

namespace agent_engine {
namespace {

TEST(TranscriptStoreTest, EnqueueFlushPersistsLatestCoalescedSnapshot) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("agent-engine-transcript-" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    ASSERT_TRUE(std::filesystem::create_directories(directory));
    {
        TranscriptStore store(directory.u8string());
        TranscriptSnapshot first;
        first.sessionId = "session";
        first.queryId = "one";
        first.messages.emplace_back(MessageRole::USER, "first");
        ASSERT_TRUE(store.enqueue(std::move(first)).ok());

        TranscriptSnapshot latest;
        latest.sessionId = "session";
        latest.queryId = "two";
        latest.messages.emplace_back(MessageRole::USER, "latest");
        ASSERT_TRUE(store.enqueue(std::move(latest)).ok());
        store.flush();
    }

    nlohmann::json persisted;
    {
        std::ifstream input(directory / "session.json", std::ios::binary);
        ASSERT_TRUE(input.is_open());
        input >> persisted;
    }
    EXPECT_EQ(persisted["query_id"], "two");
    EXPECT_EQ(persisted["messages"][0]["content"], "latest");
    std::filesystem::remove_all(directory);
}

}  // namespace
}  // namespace agent_engine
