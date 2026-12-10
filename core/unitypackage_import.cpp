// Unpacks a .unitypackage (a gzipped tar of guid/asset, guid/asset.meta and guid/pathname entries) into a
// project folder: the avatar's FBX as model.fbx, the textures its materials use, and materials.txt, which
// tells the FBX importer which Unity material each mesh slot shows.
//
// Materials are found the way Unity finds them: the prefab's material overrides first, then the FBX's
// remapped materials (externalObjects in its .meta), then a package material with the slot's name.
#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <sys/stat.h>
#include <unordered_map>

#include "scene.h"
#include "third_party/ufbx.h"

namespace avi {
namespace {

// ------------------------------------------------------------------ tar over gzip

class TarReader {
public:
    explicit TarReader(const std::string& path) { gz_ = gzopen(path.c_str(), "rb"); }
    ~TarReader() { if (gz_) gzclose(gz_); }
    bool ok() const { return gz_ != nullptr; }

    // Moves to the next file entry. Skips whatever of the current entry was not read.
    bool next(std::string& name, uint64_t& size) {
        if (!gz_) return false;
        skip(remaining_ + padding_);
        remaining_ = padding_ = 0;
        std::string longName;
        for (;;) {
            uint8_t h[512];
            if (gzread(gz_, h, 512) != 512) return false;
            bool empty = std::all_of(h, h + 512, [](uint8_t c) { return c == 0; });
            if (empty) return false;
            uint64_t sz = octal(reinterpret_cast<const char*>(h + 124), 12);
            char type = char(h[156]);
            uint64_t pad = (512 - sz % 512) % 512;
            if (type == 'L') {  // GNU long name for the next entry
                longName.resize(sz);
                if (gzread(gz_, &longName[0], unsigned(sz)) != int(sz)) return false;
                longName.resize(strnlen(longName.c_str(), longName.size()));
                skip(pad);
                continue;
            }
            if (type == 'x' || type == 'g') {  // PAX header: look for a path record
                std::string pax(sz, '\0');
                if (gzread(gz_, &pax[0], unsigned(sz)) != int(sz)) return false;
                size_t at = pax.find(" path=");
                if (at != std::string::npos) {
                    size_t end = pax.find('\n', at);
                    longName = pax.substr(at + 6, end == std::string::npos ? std::string::npos : end - at - 6);
                }
                skip(pad);
                continue;
            }
            if (type != '0' && type != '\0') {  // directories and links
                skip(sz + pad);
                longName.clear();
                continue;
            }
            if (!longName.empty()) {
                name = longName;
            } else {
                std::string prefix(reinterpret_cast<const char*>(h + 345), strnlen(reinterpret_cast<const char*>(h + 345), 155));
                name.assign(reinterpret_cast<const char*>(h), strnlen(reinterpret_cast<const char*>(h), 100));
                if (!prefix.empty()) name = prefix + "/" + name;
            }
            if (name.compare(0, 2, "./") == 0) name.erase(0, 2);
            size = sz;
            remaining_ = sz;
            padding_ = pad;
            return true;
        }
    }

    bool read(std::vector<uint8_t>& out) {
        out.resize(size_t(remaining_));
        size_t done = 0;
        while (done < out.size()) {
            unsigned chunk = unsigned(std::min<size_t>(out.size() - done, 1u << 30));
            int r = gzread(gz_, out.data() + done, chunk);
            if (r <= 0) return false;
            done += size_t(r);
        }
        remaining_ = 0;
        return true;
    }

    std::string text() {
        std::vector<uint8_t> b;
        if (!read(b)) return {};
        return std::string(b.begin(), b.end());
    }

private:
    static uint64_t octal(const char* s, int n) {
        uint64_t v = 0;
        for (int i = 0; i < n && s[i]; i++) {
            if (s[i] < '0' || s[i] > '7') continue;
            v = v * 8 + uint64_t(s[i] - '0');
        }
        return v;
    }

    void skip(uint64_t n) {
        char buf[65536];
        while (n > 0) {
            unsigned chunk = unsigned(std::min<uint64_t>(n, sizeof(buf)));
            int r = gzread(gz_, buf, chunk);
            if (r <= 0) return;
            n -= uint64_t(r);
        }
    }

    gzFile gz_ = nullptr;
    uint64_t remaining_ = 0;
    uint64_t padding_ = 0;
};

// ------------------------------------------------------------------ Unity YAML, just enough of it

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string extension(const std::string& path) {
    size_t dot = path.find_last_of('.');
    size_t slash = path.find_last_of('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    return lower(path.substr(dot + 1));
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::stringstream ss(text);
    std::string l;
    while (std::getline(ss, l)) out.push_back(l);
    return out;
}

// "{fileID: 2100000, guid: abc, type: 2}" -> value of key, or empty.
std::string inlineValue(const std::string& line, const char* key) {
    std::string k = std::string(key) + ":";
    size_t at = line.find(k);
    if (at == std::string::npos) return {};
    at += k.size();
    size_t end = line.find_first_of(",}", at);
    return trim(line.substr(at, end == std::string::npos ? std::string::npos : end - at));
}

// The YAML key of a line: "  - _MainTex:" -> "_MainTex".
std::string keyOf(const std::string& line) {
    std::string t = trim(line);
    if (t.compare(0, 2, "- ") == 0) t = trim(t.substr(2));
    size_t colon = t.find(':');
    return colon == std::string::npos ? std::string() : t.substr(0, colon);
}

struct UnityMaterial {
    std::string name;
    float color[4] = {1, 1, 1, 1};
    std::string textureGuid;
};

// Reads the main texture and main color of a .mat, for the common shaders (Standard, lilToon, Poiyomi, URP).
UnityMaterial parseMaterial(const std::string& text) {
    UnityMaterial m;
    std::vector<std::string> ls = lines(text);
    static const char* textures[] = {"_MainTex", "_BaseMap", "_BaseColorMap", "_MainTexture", "_Albedo"};
    static const char* colors[] = {"_Color", "_BaseColor", "_MainColor"};
    int texRank = 99, colorRank = 99;

    for (size_t i = 0; i < ls.size(); i++) {
        std::string t = trim(ls[i]);
        if (t.compare(0, 7, "m_Name:") == 0 && m.name.empty()) m.name = trim(t.substr(7));
        std::string key = keyOf(ls[i]);
        // Old serialisation: "- first:\n    name: _MainTex\n  second: ..."
        if (key == "name" && i > 0 && trim(ls[i - 1]).find("first:") != std::string::npos) key = trim(t.substr(5));
        for (int r = 0; r < 5; r++) {
            if (key != textures[r] || r >= texRank) continue;
            for (size_t j = i; j < std::min(ls.size(), i + 5); j++) {
                if (ls[j].find("m_Texture:") == std::string::npos) continue;
                std::string guid = inlineValue(ls[j], "guid");
                if (!guid.empty() && inlineValue(ls[j], "fileID") != "0") { m.textureGuid = guid; texRank = r; }
                break;
            }
        }
        for (int r = 0; r < 3; r++) {
            if (key != colors[r] || r >= colorRank) continue;
            for (size_t j = i; j < std::min(ls.size(), i + 4); j++) {
                if (ls[j].find("{r:") == std::string::npos) continue;
                const char* ch[4] = {"r", "g", "b", "a"};
                for (int k = 0; k < 4; k++) {
                    std::string v = inlineValue(ls[j].substr(ls[j].find('{')), ch[k]);
                    if (!v.empty()) m.color[k] = float(std::atof(v.c_str()));
                }
                colorRank = r;
                break;
            }
        }
    }
    return m;
}

// From an FBX's .meta: fileID -> object name, and material name -> remapped material guid.
struct FbxMeta {
    std::unordered_map<std::string, std::string> names;
    std::map<std::string, std::string> remap;
};

FbxMeta parseFbxMeta(const std::string& text) {
    FbxMeta m;
    std::vector<std::string> ls = lines(text);
    enum { None, Recycle, Table, External } section = None;
    for (size_t i = 0; i < ls.size(); i++) {
        std::string t = trim(ls[i]);
        size_t indent = ls[i].find_first_not_of(' ');
        if (indent == 2 && !t.empty() && t[0] != '-') {
            section = t == "fileIDToRecycleName:" ? Recycle
                    : t == "internalIDToNameTable:" ? Table
                    : t == "externalObjects:" ? External
                    : None;
            continue;
        }
        if (section == Recycle) {
            size_t colon = t.find(':');
            if (colon != std::string::npos) m.names[trim(t.substr(0, colon))] = trim(t.substr(colon + 1));
        } else if (section == Table && t.compare(0, 8, "- first:") == 0 && i + 2 < ls.size()) {
            // - first:\n      137: -123\n    second: Body
            std::string idLine = trim(ls[i + 1]);
            std::string nameLine = trim(ls[i + 2]);
            size_t colon = idLine.find(':');
            if (colon != std::string::npos && nameLine.compare(0, 7, "second:") == 0)
                m.names[trim(idLine.substr(colon + 1))] = trim(nameLine.substr(7));
        } else if (section == External && t.compare(0, 8, "- first:") == 0) {
            std::string type, name, guid;
            for (size_t j = i + 1; j < std::min(ls.size(), i + 6); j++) {
                std::string u = trim(ls[j]);
                if (u.compare(0, 5, "type:") == 0) type = trim(u.substr(5));
                else if (u.compare(0, 5, "name:") == 0) name = trim(u.substr(5));
                else if (u.compare(0, 7, "second:") == 0) guid = inlineValue(u, "guid");
            }
            if (type.find("Material") != std::string::npos && !name.empty() && !guid.empty()) m.remap[name] = guid;
        }
    }
    return m;
}

using SlotKey = std::pair<std::string, int>;  // renderer or mesh name, material slot

// Material overrides a prefab puts on the FBX's renderers, by renderer name and by mesh name.
struct PrefabMaterials {
    std::map<SlotKey, std::string> byRenderer;
    std::map<SlotKey, std::string> byMesh;
    int count() const { return int(byRenderer.size() + byMesh.size()); }
};

PrefabMaterials parsePrefab(const std::string& text, const std::string& fbxGuid, const FbxMeta& meta) {
    PrefabMaterials out;
    std::vector<std::string> ls = lines(text);
    auto nameOf = [&](const std::string& fileID) -> std::string {
        auto it = meta.names.find(fileID);
        return it == meta.names.end() ? std::string() : it->second;
    };

    for (size_t i = 0; i < ls.size(); i++) {
        std::string t = trim(ls[i]);
        // A PrefabInstance of the FBX: "- target: {fileID: X, guid: G}" "propertyPath: m_Materials.Array.data[N]"
        if (t.compare(0, 8, "- target") == 0 && inlineValue(t, "guid") == fbxGuid && i + 3 < ls.size()) {
            std::string path = trim(ls[i + 1]);
            const char* prop = "propertyPath: m_Materials.Array.data[";
            if (path.compare(0, std::strlen(prop), prop) != 0) continue;
            int slot = std::atoi(path.c_str() + std::strlen(prop));
            for (size_t j = i + 2; j < std::min(ls.size(), i + 5); j++) {
                if (ls[j].find("objectReference:") == std::string::npos) continue;
                std::string guid = inlineValue(ls[j], "guid");
                std::string name = nameOf(inlineValue(t, "fileID"));
                if (!guid.empty() && !name.empty()) out.byRenderer[{name, slot}] = guid;
                break;
            }
        }
        // A renderer component in the prefab that draws one of the FBX's meshes.
        if (t == "SkinnedMeshRenderer:") {
            std::string meshName;
            std::vector<std::string> mats;
            for (size_t j = i + 1; j < ls.size() && ls[j].compare(0, 3, "---") != 0; j++) {
                std::string u = trim(ls[j]);
                if (u.compare(0, 7, "m_Mesh:") == 0 && inlineValue(u, "guid") == fbxGuid) meshName = nameOf(inlineValue(u, "fileID"));
                if (u == "m_Materials:") {
                    for (size_t k = j + 1; k < ls.size(); k++) {
                        std::string v = trim(ls[k]);
                        if (v.compare(0, 2, "- ") != 0 || v.find("fileID") == std::string::npos) break;
                        mats.push_back(inlineValue(v, "guid"));
                    }
                }
            }
            if (!meshName.empty())
                for (size_t s = 0; s < mats.size(); s++)
                    if (!mats[s].empty()) out.byMesh[{meshName, int(s)}] = mats[s];
        }
    }
    return out;
}

bool writeFile(const std::string& path, const void* data, size_t size) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(static_cast<const char*>(data), std::streamsize(size));
    return bool(out);
}

bool fail(std::string* error, const std::string& why) {
    if (error) *error = why;
    return false;
}

}  // namespace

bool importUnityPackage(const std::string& package, const std::string& outDir, std::string* error) {
    const std::string dir = outDir.empty() || outDir.back() == '/' ? outDir : outDir + "/";

    // Pass 1: every asset's path, size and .meta.
    std::map<std::string, std::string> paths, metas;
    std::map<std::string, uint64_t> sizes;
    {
        TarReader tar(package);
        if (!tar.ok()) return fail(error, "cannot read package");
        std::string name;
        uint64_t size;
        while (tar.next(name, size)) {
            size_t slash = name.find('/');
            if (slash == std::string::npos) continue;
            std::string guid = name.substr(0, slash), leaf = name.substr(slash + 1);
            if (leaf == "pathname") {
                std::vector<std::string> first = lines(tar.text());
                if (!first.empty()) paths[guid] = trim(first[0]);
            }
            else if (leaf == "asset") sizes[guid] = size;
            else if (leaf == "asset.meta" && size < (4u << 20)) metas[guid] = tar.text();
        }
    }
    if (paths.empty()) return fail(error, "not a Unity package");

    std::vector<std::string> fbxs, prefabs, mats;
    for (const auto& [guid, path] : paths) {
        if (!sizes.count(guid)) continue;
        std::string ext = extension(path);
        if (ext == "fbx") fbxs.push_back(guid);
        else if (ext == "prefab") prefabs.push_back(guid);
        else if (ext == "mat") mats.push_back(guid);
    }
    if (fbxs.empty()) return fail(error, "no FBX in package");

    // Pass 2: prefabs, materials, and the FBX files themselves.
    std::set<std::string> want(prefabs.begin(), prefabs.end());
    want.insert(mats.begin(), mats.end());
    std::map<std::string, std::string> texts;
    std::map<std::string, std::vector<uint8_t>> fbxBytes;
    std::set<std::string> fbxSet(fbxs.begin(), fbxs.end());
    {
        TarReader tar(package);
        std::string name;
        uint64_t size;
        while (tar.next(name, size)) {
            size_t slash = name.find('/');
            if (slash == std::string::npos || name.substr(slash + 1) != "asset") continue;
            std::string guid = name.substr(0, slash);
            if (want.count(guid) && size < (64u << 20)) texts[guid] = tar.text();
            else if (fbxSet.count(guid)) tar.read(fbxBytes[guid]);
        }
    }

    // The avatar is the FBX the prefabs use most; with no prefab, the biggest one.
    std::string chosen;
    int bestRefs = -1;
    uint64_t bestSize = 0;
    for (const std::string& g : fbxs) {
        int refs = 0;
        for (const std::string& p : prefabs) {
            const std::string& t = texts[p];
            for (size_t at = t.find("guid: " + g); at != std::string::npos; at = t.find("guid: " + g, at + 1)) refs++;
        }
        uint64_t sz = sizes[g];
        if (refs > bestRefs || (refs == bestRefs && sz > bestSize)) { chosen = g; bestRefs = refs; bestSize = sz; }
    }
    const std::vector<uint8_t>& model = fbxBytes[chosen];
    if (model.empty()) return fail(error, "FBX could not be read");
    FbxMeta meta = parseFbxMeta(metas[chosen]);

    // The prefab that overrides the most of this FBX's materials speaks for the avatar.
    PrefabMaterials prefab;
    for (const std::string& p : prefabs) {
        PrefabMaterials pm = parsePrefab(texts[p], chosen, meta);
        if (pm.count() > prefab.count()) prefab = std::move(pm);
    }

    std::map<std::string, UnityMaterial> materials;
    std::map<std::string, std::string> materialByName;
    for (const std::string& g : mats) {
        materials[g] = parseMaterial(texts[g]);
        materialByName.emplace(materials[g].name, g);
    }

    // Every mesh slot of the FBX, resolved to a Unity material.
    ufbx_load_opts opts = {};
    opts.ignore_missing_external_files = true;
    ufbx_error err;
    ufbx_scene* fbx = ufbx_load_memory(model.data(), model.size(), &opts, &err);
    if (!fbx) return fail(error, std::string(err.description.data, err.description.length));

    std::ostringstream table;
    std::set<std::string> textureGuids;
    for (size_t n = 0; n < fbx->nodes.count; n++) {
        const ufbx_node* node = fbx->nodes.data[n];
        const ufbx_mesh* mesh = node->mesh;
        if (!mesh) continue;
        std::string nodeName(node->name.data, node->name.length);
        if (nodeName.empty()) nodeName.assign(mesh->name.data, mesh->name.length);
        std::string meshName(mesh->name.data, mesh->name.length);
        const ufbx_material_list& list = node->materials.count == mesh->materials.count && node->materials.count
                                             ? node->materials
                                             : mesh->materials;
        size_t slots = std::max<size_t>(1, list.count);
        for (size_t s = 0; s < slots; s++) {
            std::string fbxMaterial = s < list.count ? std::string(list.data[s]->name.data, list.data[s]->name.length) : "";
            std::string guid;
            auto r = prefab.byRenderer.find({nodeName, int(s)});
            // Unity names a model's meshes after their nodes, but keep the FBX mesh name as a fallback.
            auto m = prefab.byMesh.find({nodeName, int(s)});
            if (m == prefab.byMesh.end()) m = prefab.byMesh.find({meshName, int(s)});
            if (r != prefab.byRenderer.end()) guid = r->second;
            else if (m != prefab.byMesh.end()) guid = m->second;
            else if (meta.remap.count(fbxMaterial)) guid = meta.remap[fbxMaterial];
            else if (materialByName.count(fbxMaterial)) guid = materialByName[fbxMaterial];
            if (guid.empty() || !materials.count(guid)) continue;

            const UnityMaterial& um = materials[guid];
            std::string texture = "-";
            std::string ext = um.textureGuid.empty() || !paths.count(um.textureGuid) ? "" : extension(paths[um.textureGuid]);
            if (ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "tga" || ext == "psd" || ext == "bmp") {
                texture = "textures/" + um.textureGuid + "." + ext;
                textureGuids.insert(um.textureGuid);
            }
            char color[96];
            std::snprintf(color, sizeof(color), "%g %g %g %g", um.color[0], um.color[1], um.color[2], um.color[3]);
            table << nodeName << '\t' << s << '\t' << color << '\t' << texture << '\t' << um.name << '\n';
        }
    }
    ufbx_free_scene(fbx);

    // Pass 3: the textures those materials use.
    mkdir((dir + "textures").c_str(), 0755);
    if (!textureGuids.empty()) {
        TarReader tar(package);
        std::string name;
        uint64_t size;
        std::vector<uint8_t> bytes;
        while (tar.next(name, size)) {
            size_t slash = name.find('/');
            if (slash == std::string::npos || name.substr(slash + 1) != "asset") continue;
            std::string guid = name.substr(0, slash);
            if (!textureGuids.count(guid) || !tar.read(bytes)) continue;
            writeFile(dir + "textures/" + guid + "." + extension(paths[guid]), bytes.data(), bytes.size());
        }
    }

    std::string t = table.str();
    if (!writeFile(dir + "materials.txt", t.data(), t.size())) return fail(error, "cannot write materials");
    if (!writeFile(dir + "model.fbx", model.data(), model.size())) return fail(error, "cannot write model");
    return true;
}

}  // namespace avi
