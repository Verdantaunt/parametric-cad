# Version history (how it works inside)

ParametricCAD keeps versions of a design the way git keeps versions of code. The code is in
`src/VersionStore.h/.cpp` (storage, no UI) and `src/AppHistory.cpp` (the Version history window).

## On disk

A design `MyPart.pcad` gets a folder `MyPart.pcad-history` next to it:

```
MyPart.pcad-history/
  HEAD                    "ref: heads/main": the branch you are on
  refs/heads/main         id of the newest version on main
  refs/heads/lighter%20version
  objects/3f/a9c1...      every snapshot and version, deflate-compressed, named by SHA-256
  format                  "1"
  README.txt
```

* **Objects never change.** An object is `design\n<the .pcad text>` or `commit\n<json>`, and its id is the
  SHA-256 of exactly those bytes. Each file is `PCADOBJ2` + the SHA-256 (hex) of the deflated bytes + those
  bytes. Reading checks that hash before unpacking (the inflate code must never see a damaged stream) and the
  object's own hash after, so a damaged file is noticed instead of loading a broken design. Older `PCADOBJ1`
  files (no packed hash) are still read. The same design saved twice is stored once.
* **A version (commit)** is JSON: `design` (id of the snapshot), `parents` (0 for the first version, 1 normally,
  2 later for merges), `message`, `author`, `time` (Unix seconds, UTC) and `changes` (the "what changed" text,
  worked out when saving by comparing features by id).
* **Branches (refs)** are the only things that change: a small file holding a version id. Names may contain
  anything except `/ \ : * ? " < > |`; in file names, characters other than letters, digits and `- _ .` are
  written as `%XX`, so Norwegian letters and spaces work on every system.

## Ready for a cloud

The history code only talks to a `vc::Store`:

| Call | Meaning |
| --- | --- |
| `hasObject(id)`, `readObject(id)`, `writeObject(id, data)` | immutable, content-addressed objects |
| `readRef(name)`, `listRefs(prefix)` | read branches |
| `updateRef(name, new, expected)` | move a branch **only if it still points at `expected`** (compare-and-swap) |
| `deleteRef(name)` | remove a branch |

`FolderStore` implements it with files. A cloud backend (`HttpStore`, say) implements the same calls against a
server, for example:

```
GET  /designs/{design}/objects/{id}        -> bytes (cacheable forever: ids never change)
PUT  /designs/{design}/objects/{id}        server checks sha256(body) == id
GET  /designs/{design}/refs?prefix=heads/
POST /designs/{design}/refs/{name}         {"value": id, "expected": oldId}  -> 409 if it moved
```

Syncing is already written and tested against a second folder (`vc::push`, `vc::pull` in VersionStore.cpp, and
`checkVersionHistory` in Check.cpp):

1. Copy the versions and snapshots the other side doesn't have (walk back from the branch tip, stop at the
   first version the other side already has).
2. Move the branch with `updateRef(..., expected = what it was)`.

Only fast-forwards are made. If both sides saved new versions on the same branch, the result is `Diverged` and
nothing is overwritten. Later this can offer "keep both as branches" or a merge (a commit with two parents).

Because ids are hashes of the contents, the same version has the same id on every computer and on the server,
there are no id clashes between people, and an upload can be resumed or repeated safely.

Things to add with a cloud: an account/owner per design, a `remote` setting per history folder
(like `git remote`), and a background push after each save.
