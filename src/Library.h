#pragma once
// The library: the folder on this PC where the program keeps saved models, projects and their documentation.
//
//   Documents/ParametricCAD/
//       Box.pcad                      a model without a project
//       Box.pcad-history/             its versions (VersionStore) and preview pictures
//       Robot arm/                    a project is a folder
//           Arm.pcad  Gripper.pcad    its models
//           Documentation/            notes (.md), pictures and other files
//       .deleted/                     what was deleted, until it is restored or removed for good
//
// Everything is plain files and folders, so the library can be copied, backed up or synced as it is.
// All paths and names are UTF-8. No drawing or window code in here (see docs/library.md).

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lib {

struct Model {
    std::string path;      // full path of the .pcad file
    std::string name;      // file name without .pcad
    std::string project;   // "" = no project
    int64_t     time = 0;  // last saved, Unix seconds
    bool        drawing = false;  // it has a technical drawing of its own
};

enum class DocKind { Note, Picture, File };
struct Doc {
    std::string path, name;  // notes: the name without .md; other files: the whole file name
    std::string project;
    DocKind     kind = DocKind::File;
    int64_t     time = 0;
    uint64_t    size = 0;
};

struct Project {
    std::string name, path;
    std::vector<Model> models;  // newest first
    std::vector<Doc>   docs;    // notes, then pictures, then files, by name
};

struct Trashed {
    std::string id;             // folder name in .deleted
    std::string kind;           // "model", "project" or "document"
    std::string name, project;  // what it was called and where it was
    int64_t     time = 0;       // when it was deleted
};

// What moved, so open files and links can follow: everything at or below `from` is now at `to`.
struct Moved {
    std::string from, to;
    std::string map(const std::string& path) const;
};

// Size and contents of a model, kept next to its preview picture.
struct Info {
    float x = 0, y = 0, z = 0;  // mm, z = height
    int   bodies = 0, joints = 0;
};

// Why this can't be the name of a model, project or note ("" = it can).
std::string checkName(const std::string& name);
std::string lower(std::string s);        // small letters, also for æøå
std::string cleanFileName(std::string s); // characters a file name can't have (and spaces) become _
bool        sameName(const std::string& a, const std::string& b);  // like Windows: capitals don't matter
bool        matches(const std::string& text, const std::string& query);  // is the search text somewhere in it?
bool        samePath(const std::string& a, const std::string& b);
bool        exists(const std::string& path);
bool        readFile(const std::string& path, std::string& data);
// Written to a temporary file first, so a crash or a full disk never leaves half a file behind.
bool        writeFile(const std::string& path, const std::string& data);
std::string stem(const std::string& path);        // "C:/x/Box.pcad" -> "Box"
std::string fileName(const std::string& path);
std::string parentName(const std::string& path);  // the name of the folder a file is in

// Preview files of a model, in its history folder
std::string previewFile(const std::string& modelPath, const char* file);  // "thumb.png", "drawing.png"
bool        previewFresh(const std::string& modelPath);  // made after the model was last changed
void        writeInfo(const std::string& modelPath, const Info& info);  // call last: it marks the previews as fresh
bool        readInfo(const std::string& modelPath, Info& info);

class Library {
public:
    explicit Library(std::string root = "") : m_root(std::move(root)) {}
    const std::string& root() const { return m_root; }

    void scan();  // read the folders again
    const std::vector<Project>& projects() const { return m_projects; }  // by name
    const std::vector<Model>&   loose() const { return m_loose; }        // models without a project
    const std::vector<Trashed>& trash() const { return m_trash; }        // newest first
    std::vector<Model> models() const;                                   // all of them, newest first
    const Project* project(const std::string& name) const;
    const Model*   model(const std::string& path) const;
    // The model a note means by this name: one in the note's own project first.
    const Model*   modelNamed(const std::string& name, const std::string& project) const;
    bool contains(const std::string& path) const;  // is this file inside the library?

    // Where a model with this name goes, and a name like it that is free ("Box", "Box 2", ...)
    std::string modelPath(const std::string& name, const std::string& project) const;
    std::string freeModelName(const std::string& name, const std::string& project) const;

    // Changes. They return false and say why in `error`. `moved` tells what is somewhere else now;
    // links between models (components) and names in notes are updated.
    bool createProject(const std::string& name, std::string& error);
    bool renameProject(const std::string& name, const std::string& to, Moved& moved, std::string& error);
    bool moveModel(const std::string& path, const std::string& project, Moved& moved, std::string& error);
    bool renameModel(const std::string& path, const std::string& to, Moved& moved, std::string& error);
    // A copy of a model file (from the library or anywhere else), with its versions. Returns its path.
    std::string copyModel(const std::string& path, const std::string& project, std::string& error);
    std::string createNote(const std::string& project, const std::string& name, std::string& error);
    std::string addFile(const std::string& project, const std::string& source, std::string& error);
    bool renameDoc(const Doc& doc, const std::string& to, Moved& moved, std::string& error);

    // Deleting moves things to .deleted; restoring puts them back (under a free name if theirs is taken).
    bool remove(const std::string& path, const char* kind, std::string& error);
    bool restore(const std::string& id, std::string& error);
    bool removeForGood(const std::string& id, std::string& error);

private:
    struct Link { int feature = 0; std::string path, rel; };
    struct Meta { int64_t stamp = 0; uint64_t size = 0; bool drawing = false; std::vector<Link> links; };
    struct Resolved { std::string model; int feature; std::string file; };

    std::string m_root;
    std::vector<Project> m_projects;
    std::vector<Model>   m_loose;
    std::vector<Trashed> m_trash;
    std::map<std::string, Meta> m_meta;  // by path: what we need to know from inside a model file

    const Meta& meta(const std::string& path);
    std::string folder(const std::string& project) const;
    std::vector<Resolved> links();
    void relink(const std::vector<Resolved>& before, const Moved& moved);
    bool movePair(const std::string& from, const std::string& to, std::string& error);
};

}  // namespace lib
