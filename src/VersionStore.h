#pragma once
// Version history for designs, built like git: every saved version is a snapshot that never changes,
// named by the SHA-256 of its contents. Branches are just names pointing at the newest version on them.
//
//   MyPart.pcad              the design you work on
//   MyPart.pcad-history/     its history (see docs/version-history.md)
//       HEAD                 "ref: heads/main", the branch you are on
//       refs/heads/<branch>  the id of the newest version on each branch
//       objects/ab/cdef...   snapshots (designs) and versions (commits), compressed
//
// Ready for a server later: the Repo only talks to a `Store` (objects in, objects out, move a branch).
// FolderStore keeps them in a folder; a cloud store implements the same few calls over the network.
// Because ids are content hashes, the same version has the same id everywhere, and syncing is
// "copy the objects the other side is missing, then move the branch" (see push / pull below).

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vc {

std::string sha256(const std::string& data);  // lowercase hex

// Where objects and branch pointers live. Objects are immutable and named by their hash;
// refs ("heads/main", ...) are the only things that change.
class Store {
public:
    virtual ~Store() = default;
    virtual bool hasObject(const std::string& id) = 0;
    virtual bool readObject(const std::string& id, std::string& data) = 0;  // the raw object bytes
    virtual bool writeObject(const std::string& id, const std::string& data) = 0;
    virtual std::string readRef(const std::string& name) = 0;               // "" if there is none
    // Moves a ref only if it still points at `expected` ("" = must not exist yet). A server does this
    // as one atomic step, so two people saving at once can't overwrite each other's versions.
    virtual bool updateRef(const std::string& name, const std::string& value, const std::string& expected) = 0;
    virtual bool deleteRef(const std::string& name) = 0;
    virtual std::vector<std::string> listRefs(const std::string& prefix) = 0;  // names starting with prefix
};

// A store in a folder on this computer (or a USB stick, network drive, synced folder...).
class FolderStore : public Store {
public:
    explicit FolderStore(std::string folder);
    const std::string& folder() const { return m_folder; }
    bool exists() const;
    bool hasObject(const std::string& id) override;
    bool readObject(const std::string& id, std::string& data) override;
    bool writeObject(const std::string& id, const std::string& data) override;
    std::string readRef(const std::string& name) override;
    bool updateRef(const std::string& name, const std::string& value, const std::string& expected) override;
    bool deleteRef(const std::string& name) override;
    std::vector<std::string> listRefs(const std::string& prefix) override;
    // HEAD is local to this copy (which branch you are on), so it lives outside the Store interface
    std::string readHead();
    bool        writeHead(const std::string& branch);

private:
    std::string m_folder;
    std::string objectPath(const std::string& id) const;
};

struct Commit {
    std::string id;
    std::string design;                 // id of the design snapshot
    std::vector<std::string> parents;   // 0 for the first version, 2 for a merge (later)
    std::string message;
    std::string author;
    int64_t     time = 0;               // seconds since 1970 (UTC)
    std::string changes;                // short "what changed" text, worked out when saved
};

// What changed between two designs, by feature (matched by their ids)
struct DesignDiff {
    std::vector<std::string> added, removed, changed;
    bool otherChanges = false;          // parameters, colours, names...
    bool empty() const { return added.empty() && removed.empty() && changed.empty() && !otherChanges; }
    std::string text() const;           // "added Extrude2, changed Sketch1"
};
DesignDiff diffDesigns(const std::string& oldText, const std::string& newText);

class Repo {
public:
    // The history folder that belongs to a design file: "C:/parts/box.pcad" -> "C:/parts/box.pcad-history"
    static std::string folderFor(const std::string& designPath);

    explicit Repo(const std::string& folder);
    bool exists() const { return m_store.exists(); }
    bool init();                         // an empty history on branch "main"
    FolderStore& store() { return m_store; }

    std::string branch();                // the branch you are on
    std::string headId();                // its newest version, "" if none yet
    std::vector<std::string> branches(); // sorted, "main" first
    std::string branchId(const std::string& name);

    // Save `designText` as a new version on the current branch. Returns its id, or "" (and `error`).
    // If nothing changed since the newest version, no new version is made and `unchanged` is set.
    std::string commit(const std::string& designText, const std::string& message, const std::string& author,
                       std::string& error, bool* unchanged = nullptr);
    bool readCommit(const std::string& id, Commit& out);
    bool readDesign(const std::string& commitId, std::string& designText);
    // Versions reachable from `from` (default: the current branch), newest first
    std::vector<Commit> log(const std::string& from = "", size_t max = 500);

    // Branches. Names: letters, digits, space, - _ . (no slashes). "" or why not.
    static std::string checkBranchName(const std::string& name);
    std::string createBranch(const std::string& name, const std::string& atCommit);
    std::string switchBranch(const std::string& name);
    std::string deleteBranch(const std::string& name);  // not the one you are on
    std::string renameBranch(const std::string& from, const std::string& to);

private:
    FolderStore m_store;
};

// Syncing with another store (a folder today, a server later). Fast-forward only: if both sides
// have new versions on the same branch, nothing is moved and Diverged is returned.
enum class SyncResult { UpToDate, Done, Diverged, Missing, Failed };
SyncResult push(Repo& local, Store& remote, const std::string& branch);
SyncResult pull(Repo& local, Store& remote, const std::string& branch);
const char* syncResultText(SyncResult r);

std::string defaultAuthor();             // the Windows user name, or "me"

}  // namespace vc
