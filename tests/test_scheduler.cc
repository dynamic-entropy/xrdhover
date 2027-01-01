#include "xrdhover/scheduler.hh"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using xrdhover::JoinUrl;
using xrdhover::PatternType;
using xrdhover::RunConfig;
using xrdhover::Scheduler;

namespace {

RunConfig Config(PatternType pattern) {
    RunConfig cfg;
    cfg.endpoint = "root://localhost:1094/";
    cfg.files = {"/a", "/b", "/c"};
    cfg.pattern = pattern;
    cfg.seed = 7;
    cfg.chunk_size = 1024;
    cfg.max_bytes = 4096;
    return cfg;
}

}  // namespace

TEST(Scheduler, WalksFilelistInOrderAndWraps) {
    const RunConfig cfg = Config(PatternType::Random);
    Scheduler sched(cfg);
    std::vector<std::string> urls;
    for (int i = 0; i < 5; ++i) urls.push_back(sched.Next().session.url);
    EXPECT_EQ(urls[0], JoinUrl(cfg.endpoint, "/a"));
    EXPECT_EQ(urls[1], JoinUrl(cfg.endpoint, "/b"));
    EXPECT_EQ(urls[2], JoinUrl(cfg.endpoint, "/c"));
    EXPECT_EQ(urls[3], JoinUrl(cfg.endpoint, "/a"));
    EXPECT_EQ(urls[4], JoinUrl(cfg.endpoint, "/b"));
}

TEST(Scheduler, PeekDoesNotSkipAFile) {
    const RunConfig cfg = Config(PatternType::Random);
    Scheduler sched(cfg);
    for (const char* path : {"/a", "/b", "/c", "/a"}) {
        const auto seed = sched.Peek().session.offset_seed;
        for (int i = 0; i < 3; ++i) EXPECT_EQ(sched.Peek().session.offset_seed, seed);
        const auto item = sched.Next();
        EXPECT_EQ(item.session.url, JoinUrl(cfg.endpoint, path));
        EXPECT_EQ(item.session.offset_seed, seed);
    }
}

TEST(Scheduler, RandomPatternDrawsOneOffsetSeedPerOpen) {
    const RunConfig cfg = Config(PatternType::Random);
    Scheduler sched(cfg);
    const auto first = sched.Next();
    const auto second = sched.Next();
    EXPECT_TRUE(first.session.random_offset);
    EXPECT_TRUE(second.session.random_offset);
    EXPECT_NE(first.session.offset_seed, second.session.offset_seed);
    EXPECT_EQ(first.session.max_bytes, 4096u);

    Scheduler again(cfg);
    EXPECT_EQ(again.Next().session.offset_seed, first.session.offset_seed);
}

TEST(Scheduler, SequentialDoesNotJump) {
    const RunConfig cfg = Config(PatternType::Sequential);
    Scheduler sched(cfg);
    const auto item = sched.Next();
    EXPECT_FALSE(item.session.random_offset);
    EXPECT_EQ(item.session.url, JoinUrl(cfg.endpoint, "/a"));
}

TEST(JoinUrl, SetsScitagFlowCgi) {
    EXPECT_EQ(JoinUrl("root://h:1094/", "/p", 0), "root://h:1094//p");
    EXPECT_EQ(JoinUrl("root://h:1094/", "/p", 196), "root://h:1094//p?scitag.flow=196");
    EXPECT_EQ(JoinUrl("root://h:1094/", "/p?authz=abc", 196),
              "root://h:1094//p?authz=abc&scitag.flow=196");
    EXPECT_EQ(JoinUrl("root://h:1094/", "/p?scitag.flow=65", 196),
              "root://h:1094//p?scitag.flow=65");
    EXPECT_EQ(JoinUrl("root://h:1094/", "/store/scitag.flow=sample.root", 65),
              "root://h:1094//store/scitag.flow=sample.root?scitag.flow=65");
}

TEST(Scheduler, OpenUrlCarriesScitag) {
    RunConfig cfg = Config(PatternType::Random);
    cfg.scitag = 196;
    Scheduler sched(cfg);
    EXPECT_EQ(sched.Next().session.url, "root://localhost:1094//a?scitag.flow=196");
}
