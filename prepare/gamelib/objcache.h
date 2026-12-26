// The objects of earlier builds of the game's library, kept in the game folder (.import/objects/<target>/) so that a
// build after an update compiles only what changed, and one cut short goes on where it stopped. An object is found by
// the SHA-256 of everything it was compiled from: the compiler's own bytes, its flags, its headers as that compiler
// preprocesses them (every macro too) and its source without the comments. What cannot be keyed that way has no key and
// is compiled each time.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace gl {

// A generated source as its key takes it: the #include lines it starts with, and the rest without comments (as it is
// when it has something a comment cannot be told from by eye, like a character literal). False for a source with no
// key: an #include further on, a line continued with a backslash, or a macro naming the file, the line or the time.
bool split_source(const std::string& text, std::string& includes, std::string& code);

class ObjectKeys {
public:
    // Runs a compiler command, its output into the log named: 0 when it worked (gamelib.cpp's step()).
    using Step = std::function<int(const std::vector<std::string>& argv, const std::string& log)>;
    // compiler: read whole; without it there are no keys. work: a folder for its files. here: folders of
    // this build, whose names in the flags do not count (a game folder moved keeps its objects); what the flags find in
    // them does.
    ObjectKeys(const std::string& compiler, const std::string& work, const std::vector<std::string>& here, Step step);
    // The key of the object `argv` (the compiler and its flags, no input or output) makes of the source; "" for none.
    // The command as the build means it: how it is then started (a precompiled header, the compiler's own command line)
    // is not in the key. Two objects of one key are the same code, not the same bytes: a COFF one names its own path.
    std::string key(const std::string& source, const std::vector<std::string>& argv);

private:
    struct Headers {
        std::once_flag once;
        std::string digest;  // "": they did not preprocess
    };
    std::string work_, compiler_;
    std::vector<std::string> here_;
    Step step_;
    std::mutex m_;
    std::map<std::string, std::unique_ptr<Headers>> headers_;  // by the flags and the #include lines
};

class ObjectCache {
public:
    explicit ObjectCache(const std::string& dir);  // "": none, every get() a miss
    bool on() const { return !dir_.empty(); }
    // The object of this key written to `obj`: only one stored whole, for this key, with the SHA-256 it was stored with
    // (a damaged one is deleted). False when there is none.
    bool get(const std::string& key, const std::string& obj);
    // Keeps the object just compiled: written beside its place and renamed. When it cannot be (a full disk), the build
    // goes on without; the last GB of the disk is left alone.
    void put(const std::string& key, const std::string& obj);
    // Deletes every object this build did not use: after a whole build, the cache holds that build's.
    void trim();
    // Deletes them all: the library did not link, and a later build must not take the same objects again.
    void clear();
    size_t hits() const { return hits_; }
    size_t damaged() const { return damaged_; }

private:
    std::string path(const std::string& key) const { return dir_ + "/" + key; }
    std::string dir_, tag_;
    std::atomic<bool> full_{false};
    std::atomic<size_t> hits_{0}, damaged_{0}, parts_{0};
    std::mutex m_;
    std::set<std::string> used_;
};

}  // namespace gl
