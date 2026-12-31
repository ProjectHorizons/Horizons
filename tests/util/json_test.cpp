// util/json.h: what a text holds, and nothing from one that isn't JSON.
#include "util/json.h"

#include "check.h"

using nx::json::parse;

int main() {
    const auto j = parse(R"({"in":{"a":"no"},"a":"q\"b\\c\u0041\u00e9\ud83d\ude00","n":12,"t":true,"z":null,"l":["x",{"k":7}]})");
    CHECK(j.text("a") == "q\"b\\cA\xc3\xa9\xf0\x9f\x98\x80");  // its own member, not the one of "in"
    CHECK(j.u64("n") == 12 && j.text("n") == "12" && j.text("t") == "true");
    CHECK(j.text("z").empty() && j.text("in").empty() && j.text("none").empty() && j.u64("a") == 0);
    CHECK(j.list("l").size() == 2 && j.list("l")[0].str == "x" && j.list("l")[1].u64("k") == 7);
    CHECK(j.list("a").empty() && j.list("none").empty());
    for (const char* bad : {"", "<html>", R"({"a":"open)", R"({"a":"b")", R"({"a":"\uZZZZ"})", R"({"a":"\u00"})"})
        CHECK(parse(bad).text("a").empty());
    return failures != 0;
}
