// Reads meshes, materials and packed textures straight from a Blender .blend file, through the file's own
// struct description (SDNA), so it follows the layout of whichever Blender version saved it.
//
// Covers files from Blender 2.8 up to the 5.x format: legacy MVert/MPoly/MLoop arrays, CustomData layers
// (3.x and 4.x) and AttributeStorage (5.x). Geometry is the base mesh in rest pose: modifiers, shape keys
// and armature poses are not applied. Textures must be packed into the file to come along.
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstring>
#include <fstream>
#include <functional>
#include <unordered_map>

#include "decompress.h"
#include "scene.h"
#include "scene_build.h"

namespace avi {
namespace {

uint32_t code4(const char* s) { uint32_t c; std::memcpy(&c, s, 4); return c; }

// ------------------------------------------------------------------ file and SDNA

struct Field {
    int type = -1;
    int offset = 0;
    int count = 1;       // array elements, 1 for a plain field
    bool pointer = false;
};

struct StructDef {
    int type = -1;
    std::unordered_map<std::string, Field> fields;
};

class Blend {
public:
    struct Block {
        uint32_t code;
        int sdna;
        uint64_t old;
        size_t len;
        size_t nr;
        const uint8_t* data;
        int owner;  // index of the ID block this data belongs to, or its own index for an ID block
    };

    bool open(std::vector<uint8_t> bytes, std::string* error) {
        file_ = std::move(bytes);
        if (!decompressInPlace(file_)) return fail(error, "damaged compression");
        if (file_.size() < 12 || std::memcmp(file_.data(), "BLENDER", 7) != 0) return fail(error, "not a .blend file");

        size_t pos;
        bool large;
        if (file_[7] == '1' && file_[8] == '7') {
            // BLENDER17-01v0500: 17 byte header, 8 byte pointers, 32 byte block headers.
            if (file_.size() < 17 || file_[12] != 'v') return fail(error, "unsupported .blend layout");
            ptr8_ = true;
            large = true;
            pos = 17;
        } else {
            ptr8_ = file_[7] == '-';
            if (file_[8] != 'v') return fail(error, "big endian .blend files are not supported");
            large = false;
            pos = 12;
        }

        int owner = -1;
        while (pos < file_.size()) {
            Block b{};
            size_t head = large ? 32 : (ptr8_ ? 24 : 20);
            if (pos + head > file_.size()) break;
            const uint8_t* h = &file_[pos];
            std::memcpy(&b.code, h, 4);
            if (large) {
                int32_t sdna; int64_t len, nr;
                std::memcpy(&sdna, h + 4, 4);
                std::memcpy(&b.old, h + 8, 8);
                std::memcpy(&len, h + 16, 8);
                std::memcpy(&nr, h + 24, 8);
                b.sdna = sdna; b.len = size_t(len); b.nr = size_t(nr);
            } else {
                int32_t len, sdna, nr;
                std::memcpy(&len, h + 4, 4);
                size_t p = 8;
                if (ptr8_) { std::memcpy(&b.old, h + p, 8); p += 8; }
                else { uint32_t o; std::memcpy(&o, h + p, 4); b.old = o; p += 4; }
                std::memcpy(&sdna, h + p, 4);
                std::memcpy(&nr, h + p + 4, 4);
                b.sdna = sdna; b.len = size_t(uint32_t(len)); b.nr = size_t(uint32_t(nr));
            }
            pos += head;
            if (b.code == code4("ENDB")) break;
            if (pos + b.len > file_.size()) return fail(error, "truncated .blend file");
            b.data = &file_[pos];
            pos += b.len;

            int index = int(blocks_.size());
            bool data = b.code == code4("DATA");
            bool meta = b.code == code4("DNA1") || b.code == code4("REND") || b.code == code4("TEST") ||
                        b.code == code4("GLOB") || b.code == code4("USER");
            if (!data && !meta) owner = index;
            b.owner = data ? owner : index;
            blocks_.push_back(b);
            if (b.code == code4("DNA1") && !readSdna(b)) return fail(error, "damaged struct description");
        }
        if (structs_.empty()) return fail(error, "no struct description");

        // Since Blender 5.0 addresses are only unique inside one ID, so data is looked up per owner first.
        for (int i = 0; i < int(blocks_.size()); i++) {
            const Block& b = blocks_[i];
            if (!b.old) continue;
            if (b.code == code4("DATA")) local_[{b.owner, b.old}] = i;
            else ids_.emplace(b.old, i);
            any_.emplace(b.old, i);
        }
        return true;
    }

    // An ID pointer (to an object, mesh, material, image) looks among ID blocks first; anything else among the
    // current ID's own data first.
    const Block* resolve(uint64_t ptr, int owner, bool idFirst = false) const {
        if (!ptr) return nullptr;
        if (idFirst) {
            auto i = ids_.find(ptr);
            if (i != ids_.end()) return &blocks_[i->second];
        }
        auto l = local_.find({owner, ptr});
        if (l != local_.end()) return &blocks_[l->second];
        auto i = ids_.find(ptr);
        if (i != ids_.end()) return &blocks_[i->second];
        auto a = any_.find(ptr);
        return a != any_.end() ? &blocks_[a->second] : nullptr;
    }

    int blockIndex(const Block* b) const { return int(b - blocks_.data()); }
    const std::vector<Block>& blocks() const { return blocks_; }
    bool ptr8() const { return ptr8_; }

    int structOf(const std::string& type) const {
        auto it = structByName_.find(type);
        return it == structByName_.end() ? -1 : it->second;
    }
    int structOfBlock(const Block& b) const {
        return b.sdna >= 0 && b.sdna < int(structs_.size()) ? b.sdna : -1;
    }
    // Structs that begin with an ID header are data-blocks of their own.
    bool isId(int st) const {
        if (st < 0) return false;
        if (types_[structs_[st].type] == "ID") return true;
        auto it = structs_[st].fields.find("id");
        return it != structs_[st].fields.end() && it->second.offset == 0 && !it->second.pointer &&
               types_[it->second.type] == "ID";
    }
    int structSize(int st) const { return st >= 0 ? typeSize_[structs_[st].type] : 0; }
    const StructDef& def(int st) const { return structs_[st]; }
    const std::string& typeName(int type) const { return types_[type]; }
    int typeSize(int type) const { return typeSize_[type]; }

private:
    static bool fail(std::string* error, const char* why) {
        if (error) *error = why;
        return false;
    }

    bool readSdna(const Block& b) {
        const uint8_t* base = b.data;
        const uint8_t* end = b.data + b.len;
        const uint8_t* p = base;
        auto align = [&] { p = base + ((p - base + 3) & ~size_t(3)); };
        auto tag = [&](const char* t) {
            if (p + 4 > end || std::memcmp(p, t, 4) != 0) return false;
            p += 4;
            return true;
        };
        auto i32 = [&] { int32_t v; std::memcpy(&v, p, 4); p += 4; return v; };
        auto i16 = [&] { int16_t v; std::memcpy(&v, p, 2); p += 2; return v; };
        auto strings = [&](std::vector<std::string>& out) {
            int n = i32();
            for (int i = 0; i < n && p < end; i++) {
                const uint8_t* s = p;
                while (p < end && *p) p++;
                out.emplace_back(reinterpret_cast<const char*>(s), p - s);
                p++;
            }
        };

        if (!tag("SDNA") || !tag("NAME")) return false;
        std::vector<std::string> names;
        strings(names);
        align();
        if (!tag("TYPE")) return false;
        strings(types_);
        align();
        if (!tag("TLEN")) return false;
        typeSize_.resize(types_.size());
        for (size_t i = 0; i < types_.size(); i++) typeSize_[i] = uint16_t(i16());
        align();
        if (!tag("STRC")) return false;
        int n = i32();
        for (int s = 0; s < n && p + 4 <= end; s++) {
            StructDef def;
            def.type = i16();
            int fields = i16();
            int offset = 0;
            for (int f = 0; f < fields && p + 4 <= end; f++) {
                int type = i16();
                const std::string& raw = names[size_t(i16())];
                Field field;
                field.type = type;
                field.pointer = !raw.empty() && (raw[0] == '*' || raw[0] == '(');
                field.offset = offset;
                std::string key;
                for (char c : raw) {
                    if (c == '[') break;
                    if (c != '*' && c != '(' && c != ')') key += c;
                }
                for (size_t open = raw.find('['); open != std::string::npos; open = raw.find('[', open + 1))
                    field.count *= std::max(1, std::atoi(raw.c_str() + open + 1));
                if (raw.find("(*") == 0) key = key.substr(0, key.find(')'));  // function pointer
                int size = field.pointer ? (ptr8_ ? 8 : 4) : typeSize_[type];
                offset += size * field.count;
                def.fields.emplace(key, field);
            }
            structByName_.emplace(types_[def.type], int(structs_.size()));
            structs_.push_back(std::move(def));
        }
        return true;
    }

    std::vector<uint8_t> file_;
    bool ptr8_ = true;
    std::vector<Block> blocks_;
    std::vector<std::string> types_;
    std::vector<int> typeSize_;
    std::vector<StructDef> structs_;
    std::unordered_map<std::string, int> structByName_;

    struct PairHash {
        size_t operator()(const std::pair<int, uint64_t>& k) const { return std::hash<uint64_t>()(k.second) ^ size_t(k.first); }
    };
    std::unordered_map<std::pair<int, uint64_t>, int, PairHash> local_;
    std::unordered_map<uint64_t, int> ids_;
    std::unordered_map<uint64_t, int> any_;
};

// One struct instance inside a block.
class Ref {
public:
    Ref() = default;
    Ref(const Blend* f, int st, const uint8_t* p, const uint8_t* end, int owner)
        : f_(f), st_(st), p_(p), end_(end), owner_(owner) {}

    explicit operator bool() const { return p_ != nullptr && st_ >= 0; }
    int owner() const { return owner_; }

    const Field* field(const char* name) const {
        if (!*this) return nullptr;
        const auto& fields = f_->def(st_).fields;
        auto it = fields.find(name);
        if (it == fields.end()) return nullptr;
        if (p_ + it->second.offset > end_) return nullptr;
        return &it->second;
    }
    bool has(const char* name) const { return field(name) != nullptr; }

    int64_t integer(const char* name, int index = 0, int64_t fallback = 0) const {
        const Field* fl = field(name);
        if (!fl || fl->pointer || index >= fl->count) return fallback;
        int size = f_->typeSize(fl->type);
        const uint8_t* at = p_ + fl->offset + size_t(index) * size;
        if (at + size > end_) return fallback;
        const std::string& t = f_->typeName(fl->type);
        bool isUnsigned = t[0] == 'u';
        switch (size) {
            case 1: return isUnsigned ? int64_t(*at) : int64_t(int8_t(*at));
            case 2: { int16_t v; std::memcpy(&v, at, 2); return isUnsigned ? int64_t(uint16_t(v)) : v; }
            case 4: { int32_t v; std::memcpy(&v, at, 4); return isUnsigned ? int64_t(uint32_t(v)) : v; }
            case 8: { int64_t v; std::memcpy(&v, at, 8); return v; }
        }
        return fallback;
    }

    float real(const char* name, int index = 0, float fallback = 0.0f) const {
        const Field* fl = field(name);
        if (!fl || fl->pointer || index >= fl->count || f_->typeName(fl->type) != "float") return fallback;
        const uint8_t* at = p_ + fl->offset + size_t(index) * 4;
        if (at + 4 > end_) return fallback;
        float v;
        std::memcpy(&v, at, 4);
        return v;
    }

    std::string text(const char* name) const {
        const Field* fl = field(name);
        if (!fl || fl->pointer) return {};
        const char* s = reinterpret_cast<const char*>(p_ + fl->offset);
        size_t max = std::min<size_t>(size_t(fl->count), size_t(end_ - (p_ + fl->offset)));
        return std::string(s, strnlen(s, max));
    }

    uint64_t pointer(const char* name, int index = 0) const {
        const Field* fl = field(name);
        if (!fl || !fl->pointer || index >= fl->count) return 0;
        return readPointer(p_ + fl->offset + size_t(index) * (f_->ptr8() ? 8 : 4));
    }

    uint64_t readPointer(const uint8_t* at) const {
        if (f_->ptr8()) {
            if (at + 8 > end_) return 0;
            uint64_t v; std::memcpy(&v, at, 8); return v;
        }
        if (at + 4 > end_) return 0;
        uint32_t v; std::memcpy(&v, at, 4); return v;
    }

    // An embedded struct field.
    Ref sub(const char* name) const {
        const Field* fl = field(name);
        if (!fl || fl->pointer) return {};
        return Ref(f_, f_->structOf(f_->typeName(fl->type)), p_ + fl->offset, end_, owner_);
    }

    const Blend::Block* target(uint64_t ptr) const { return f_->resolve(ptr, owner_); }

    // Follows a pointer field to the struct it points at, typed by the field unless a type is given.
    Ref deref(const char* name, const char* type = nullptr) const {
        const Field* fl = field(name);
        if (!fl || !fl->pointer) return {};
        return at(pointer(name), type ? type : f_->typeName(fl->type).c_str());
    }

    Ref at(uint64_t ptr, const char* type) const {
        int st = f_->structOf(type);
        const Blend::Block* b = f_->resolve(ptr, owner_, f_->isId(st));
        if (!b) return {};
        if (st < 0) st = f_->structOfBlock(*b);
        int owner = b->code == code4("DATA") ? owner_ : f_->blockIndex(b);
        return Ref(f_, st, b->data, b->data + b->len, owner);
    }

    // The items of a ListBase field.
    std::vector<Ref> list(const char* name, const char* type) const {
        std::vector<Ref> out;
        Ref lb = sub(name);
        uint64_t p = lb ? lb.pointer("first") : 0;
        for (int guard = 0; p && guard < 100000; guard++) {
            Ref item = at(p, type);
            if (!item) break;
            out.push_back(item);
            p = item.pointer("next");
        }
        return out;
    }

    const uint8_t* data() const { return p_; }
    const Blend* file() const { return f_; }

private:
    const Blend* f_ = nullptr;
    int st_ = -1;
    const uint8_t* p_ = nullptr;
    const uint8_t* end_ = nullptr;
    int owner_ = -1;
};

// ------------------------------------------------------------------ mesh data

// Raw bytes behind a pointer, at least size bytes, or null.
const uint8_t* array(const Ref& owner, uint64_t ptr, size_t size) {
    const Blend::Block* b = owner.target(ptr);
    return b && b->len >= size ? b->data : nullptr;
}

struct MeshData {
    std::vector<float> positions;        // xyz per vertex
    std::vector<int32_t> faceOffsets;    // faces + 1
    std::vector<int32_t> cornerVerts;
    std::vector<float> uvs;              // uv per corner, may be empty
    std::vector<int32_t> faceMaterials;  // may be empty
};

template <typename T>
void copyArray(const uint8_t* src, size_t count, size_t stride, size_t offset, std::vector<T>& out, size_t components) {
    out.resize(count * components);
    for (size_t i = 0; i < count; i++) std::memcpy(&out[i * components], src + i * stride + offset, sizeof(T) * components);
}

// 5.x: attributes live in Mesh.attribute_storage.
void readAttributeStorage(const Ref& me, int verts, int faces, int corners, const std::string& uvName, MeshData& m) {
    Ref storage = me.sub("attribute_storage");
    if (!storage) return;
    int n = int(storage.integer("dna_attributes_num"));
    const Blend::Block* b = me.target(storage.pointer("dna_attributes"));
    int st = me.file()->structOf("Attribute");
    int size = me.file()->structSize(st);
    if (!b || n <= 0 || size <= 0 || b->len < size_t(n) * size_t(size)) return;

    bool uvFound = false;
    for (int i = 0; i < n; i++) {
        Ref a(me.file(), st, b->data + size_t(i) * size, b->data + b->len, me.owner());
        const Blend::Block* nameBlock = a.target(a.pointer("name"));
        if (!nameBlock) continue;
        std::string name(reinterpret_cast<const char*>(nameBlock->data), strnlen(reinterpret_cast<const char*>(nameBlock->data), nameBlock->len));
        int type = int(a.integer("data_type"));
        int domain = int(a.integer("domain"));
        bool single = a.integer("storage_type") == 1;
        Ref holder = a.deref("data", single ? "AttributeSingle" : "AttributeArray");
        if (!holder) continue;
        uint64_t ptr = holder.pointer("data");

        // AttrType: Int32 = 3, Float2 = 6, Float3 = 7. Domain: point 0, face 2, corner 3.
        if (name == "position" && type == 7 && domain == 0 && !single) {
            if (const uint8_t* d = array(me, ptr, size_t(verts) * 12)) copyArray(d, size_t(verts), 12, 0, m.positions, 3);
        } else if (name == ".corner_vert" && type == 3 && domain == 3 && !single) {
            if (const uint8_t* d = array(me, ptr, size_t(corners) * 4)) copyArray(d, size_t(corners), 4, 0, m.cornerVerts, 1);
        } else if (name == "material_index" && type == 3 && domain == 2) {
            if (single) {
                if (const uint8_t* d = array(me, ptr, 4)) { int32_t v; std::memcpy(&v, d, 4); m.faceMaterials.assign(size_t(faces), v); }
            } else if (const uint8_t* d = array(me, ptr, size_t(faces) * 4)) {
                copyArray(d, size_t(faces), 4, 0, m.faceMaterials, 1);
            }
        } else if (type == 6 && domain == 3 && !single && !name.empty() && name[0] != '.') {
            bool wanted = uvName.empty() ? !uvFound : name == uvName;
            if (wanted) {
                if (const uint8_t* d = array(me, ptr, size_t(corners) * 8)) {
                    copyArray(d, size_t(corners), 8, 0, m.uvs, 2);
                    uvFound = true;
                }
            }
        }
    }
}

// 3.x and 4.x: attributes live in CustomData layers; older files keep UVs as MLoopUV layers.
void readCustomData(const Ref& me, int verts, int faces, int corners, MeshData& m) {
    const Blend* f = me.file();
    int st = f->structOf("CustomDataLayer");
    int layerSize = f->structSize(st);
    if (st < 0) return;

    auto layers = [&](const char* name, const char* oldName) {
        std::vector<Ref> out;
        Ref cd = me.sub(name);
        if (!cd) cd = me.sub(oldName);
        if (!cd) return out;
        int n = int(cd.integer("totlayer"));
        const Blend::Block* b = me.target(cd.pointer("layers"));
        if (!b || n <= 0 || b->len < size_t(n) * size_t(layerSize)) return out;
        for (int i = 0; i < n; i++) out.emplace_back(f, st, b->data + size_t(i) * layerSize, b->data + b->len, me.owner());
        return out;
    };

    // CustomData types: CD_PROP_INT32 = 11, CD_MLOOPUV = 16, CD_PROP_FLOAT3 = 48, CD_PROP_FLOAT2 = 49.
    for (const Ref& l : layers("vert_data", "vdata")) {
        if (l.integer("type") == 48 && l.text("name") == "position" && m.positions.empty())
            if (const uint8_t* d = array(me, l.pointer("data"), size_t(verts) * 12)) copyArray(d, size_t(verts), 12, 0, m.positions, 3);
    }
    for (const Ref& l : layers("face_data", "pdata")) {
        if (l.integer("type") == 11 && l.text("name") == "material_index" && m.faceMaterials.empty())
            if (const uint8_t* d = array(me, l.pointer("data"), size_t(faces) * 4)) copyArray(d, size_t(faces), 4, 0, m.faceMaterials, 1);
    }
    std::vector<Ref> uvLayers;
    for (const Ref& l : layers("corner_data", "ldata")) {
        int type = int(l.integer("type"));
        std::string name = l.text("name");
        if (type == 11 && name == ".corner_vert" && m.cornerVerts.empty()) {
            if (const uint8_t* d = array(me, l.pointer("data"), size_t(corners) * 4)) copyArray(d, size_t(corners), 4, 0, m.cornerVerts, 1);
        } else if ((type == 49 || type == 16) && !name.empty() && name[0] != '.') {
            uvLayers.push_back(l);
        }
    }
    if (m.uvs.empty() && !uvLayers.empty()) {
        // The layer marked for rendering, counted from the first UV layer.
        int active = int(uvLayers[0].integer("active_rnd"));
        const Ref& l = uvLayers[size_t(active >= 0 && active < int(uvLayers.size()) ? active : 0)];
        size_t stride = l.integer("type") == 16 ? size_t(std::max(8, f->structSize(f->structOf("MLoopUV")))) : 8;
        if (const uint8_t* d = array(me, l.pointer("data"), size_t(corners) * stride)) copyArray(d, size_t(corners), stride, 0, m.uvs, 2);
    }
}

// Before 3.4/3.5: MVert, MPoly and MLoop arrays.
void readLegacy(const Ref& me, int verts, int faces, int corners, MeshData& m) {
    const Blend* f = me.file();
    if (m.positions.empty()) {
        int st = f->structOf("MVert");
        Ref first = me.deref("mvert", "MVert");
        size_t stride = size_t(f->structSize(st));
        if (first && stride && first.has("co")) {
            int off = f->def(st).fields.at("co").offset;
            if (const uint8_t* d = array(me, me.pointer("mvert"), size_t(verts) * stride)) copyArray(d, size_t(verts), stride, size_t(off), m.positions, 3);
        }
    }
    if (m.cornerVerts.empty()) {
        int st = f->structOf("MLoop");
        size_t stride = size_t(f->structSize(st));
        if (st >= 0 && stride && f->def(st).fields.count("v")) {
            int off = f->def(st).fields.at("v").offset;
            if (const uint8_t* d = array(me, me.pointer("mloop"), size_t(corners) * stride)) copyArray(d, size_t(corners), stride, size_t(off), m.cornerVerts, 1);
        }
    }
    if (m.faceOffsets.empty()) {
        int st = f->structOf("MPoly");
        size_t stride = size_t(f->structSize(st));
        const uint8_t* d = st >= 0 && stride ? array(me, me.pointer("mpoly"), size_t(faces) * stride) : nullptr;
        if (d) {
            m.faceOffsets.resize(size_t(faces) + 1);
            bool mats = m.faceMaterials.empty();
            if (mats) m.faceMaterials.resize(size_t(faces));
            for (int i = 0; i < faces; i++) {
                Ref p(f, st, d + size_t(i) * stride, d + size_t(faces) * stride, me.owner());
                m.faceOffsets[size_t(i)] = int32_t(p.integer("loopstart"));
                if (mats) m.faceMaterials[size_t(i)] = int32_t(p.integer("mat_nr"));
                if (i == faces - 1) m.faceOffsets[size_t(faces)] = int32_t(p.integer("loopstart") + p.integer("totloop"));
            }
        }
    }
}

bool readMesh(const Ref& me, MeshData& m) {
    int verts = int(me.integer("totvert"));
    int faces = int(me.has("faces_num") ? me.integer("faces_num") : me.integer("totpoly"));
    int corners = int(me.has("corners_num") ? me.integer("corners_num") : me.integer("totloop"));
    if (verts <= 0 || faces <= 0 || corners <= 0) return false;

    std::string uvName;
    if (const Blend::Block* b = me.target(me.pointer("default_uv_map_attribute")))
        uvName.assign(reinterpret_cast<const char*>(b->data), strnlen(reinterpret_cast<const char*>(b->data), b->len));

    uint64_t offsets = me.pointer(me.has("face_offset_indices") ? "face_offset_indices" : "poly_offset_indices");
    if (const uint8_t* d = array(me, offsets, (size_t(faces) + 1) * 4)) copyArray(d, size_t(faces) + 1, 4, 0, m.faceOffsets, 1);

    readAttributeStorage(me, verts, faces, corners, uvName, m);
    readCustomData(me, verts, faces, corners, m);
    readLegacy(me, verts, faces, corners, m);

    if (m.positions.size() != size_t(verts) * 3 || m.cornerVerts.size() != size_t(corners) ||
        m.faceOffsets.size() != size_t(faces) + 1)
        return false;
    if (!m.uvs.empty() && m.uvs.size() != size_t(corners) * 2) m.uvs.clear();
    if (!m.faceMaterials.empty() && m.faceMaterials.size() != size_t(faces)) m.faceMaterials.clear();
    return true;
}

// ------------------------------------------------------------------ transforms

struct Mat4 {
    float m[16];  // column major
    static Mat4 identity() { Mat4 r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f; return r; }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r{};
        for (int c = 0; c < 4; c++)
            for (int rr = 0; rr < 4; rr++) {
                float s = 0.0f;
                for (int k = 0; k < 4; k++) s += m[k * 4 + rr] * b.m[c * 4 + k];
                r.m[c * 4 + rr] = s;
            }
        return r;
    }
    void apply(const float in[3], float out[3]) const {
        for (int r = 0; r < 3; r++) out[r] = m[r] * in[0] + m[4 + r] * in[1] + m[8 + r] * in[2] + m[12 + r];
    }
};

using Mat3 = std::array<float, 9>;  // row major

Mat3 mul3(const Mat3& a, const Mat3& b) {
    Mat3 r{};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++) r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
    return r;
}

Mat3 axisRotation(int axis, float a) {
    float c = std::cos(a), s = std::sin(a);
    switch (axis) {
        case 0: return {1, 0, 0, 0, c, -s, 0, s, c};
        case 1: return {c, 0, s, 0, 1, 0, -s, 0, c};
        default: return {c, -s, 0, s, c, 0, 0, 0, 1};
    }
}

// Blender rotation modes: 1 XYZ, 2 XZY, 3 YXZ, 4 YZX, 5 ZXY, 6 ZYX (first letter applied first).
Mat3 euler(const float r[3], int mode) {
    static const int orders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    const int* o = orders[(mode >= 1 && mode <= 6) ? mode - 1 : 0];
    return mul3(axisRotation(o[2], r[o[2]]), mul3(axisRotation(o[1], r[o[1]]), axisRotation(o[0], r[o[0]])));
}

Mat3 quaternion(float w, float x, float y, float z) {
    float n = std::sqrt(w * w + x * x + y * y + z * z);
    if (n <= 0.0f) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    w /= n; x /= n; y /= n; z /= n;
    return {1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y),
            2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x),
            2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)};
}

Mat3 axisAngle(const float axis[3], float angle) {
    float n = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (n <= 0.0f) return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    float s = std::sin(angle * 0.5f) / n;
    return quaternion(std::cos(angle * 0.5f), axis[0] * s, axis[1] * s, axis[2] * s);
}

Mat4 localMatrix(const Ref& ob) {
    float loc[3], rot[3], drot[3], size[3], axis[3], daxis[3];
    for (int k = 0; k < 3; k++) {
        loc[k] = ob.real("loc", k) + ob.real("dloc", k);
        rot[k] = ob.real("rot", k);
        drot[k] = ob.real("drot", k);
        float ds = ob.has("dscale") ? ob.real("dscale", k, 1.0f) : ob.real("dsize", k, 1.0f);
        size[k] = ob.real("size", k, 1.0f) * ds;
        axis[k] = ob.real("rotAxis", k);
        daxis[k] = ob.real("drotAxis", k);
    }
    int mode = int(ob.integer("rotmode", 0, 1));
    Mat3 r;
    if (mode == 0) {
        r = mul3(quaternion(ob.real("dquat", 0, 1), ob.real("dquat", 1), ob.real("dquat", 2), ob.real("dquat", 3)),
                 quaternion(ob.real("quat", 0, 1), ob.real("quat", 1), ob.real("quat", 2), ob.real("quat", 3)));
    } else if (mode == -1) {
        r = mul3(axisAngle(daxis, ob.real("drotAngle")), axisAngle(axis, ob.real("rotAngle")));
    } else {
        r = mul3(euler(drot, mode), euler(rot, mode));
    }
    Mat4 out = Mat4::identity();
    for (int c = 0; c < 3; c++) {
        for (int rr = 0; rr < 3; rr++) out.m[c * 4 + rr] = r[rr * 3 + c] * size[c];
        out.m[12 + c] = loc[c];
    }
    return out;
}

Mat4 matrixField(const Ref& ob, const char* name) {
    Mat4 m = Mat4::identity();
    if (!ob.has(name)) return m;
    for (int i = 0; i < 16; i++) m.m[i] = ob.real(name, i, m.m[i]);
    return m;
}

Mat4 worldMatrix(const Ref& ob, int depth = 0) {
    Mat4 local = localMatrix(ob);
    Ref parent = depth < 64 ? ob.deref("parent", "Object") : Ref();
    if (!parent) return local;
    return worldMatrix(parent, depth + 1) * matrixField(ob, "parentinv") * local;
}

// ------------------------------------------------------------------ materials

std::string idName(const Ref& id) {
    Ref head = id.sub("id");
    std::string n = head ? head.text("name") : std::string();
    return n.size() > 2 ? n.substr(2) : n;  // drop the two letter type code
}

class Materials {
public:
    explicit Materials(Scene& scene) : scene_(scene) {}

    int get(const Ref& ma) {
        if (!ma) return -1;
        auto it = byData_.find(ma.data());
        if (it != byData_.end()) return it->second;

        Material out;
        out.name = idName(ma);
        out.color[0] = ma.real("r", 0, 0.8f);
        out.color[1] = ma.real("g", 0, 0.8f);
        out.color[2] = ma.real("b", 0, 0.8f);
        out.color[3] = ma.real("a", 0, 1.0f);
        fromNodes(ma, out);
        scene_.materials.push_back(std::move(out));
        return byData_[ma.data()] = int(scene_.materials.size()) - 1;
    }

private:
    // The base color of the surface shader, and the image texture feeding it.
    void fromNodes(const Ref& ma, Material& out) {
        Ref tree = ma.deref("nodetree", "bNodeTree");
        if (!tree) return;
        std::vector<Ref> nodes = tree.list("nodes", "bNode");
        std::vector<Ref> links = tree.list("links", "bNodeLink");

        auto linkInto = [&](const uint8_t* node, const char* socket) -> Ref {
            for (const Ref& l : links) {
                Ref to = l.deref("tonode", "bNode");
                Ref sock = l.deref("tosock", "bNodeSocket");
                if (to && sock && to.data() == node && sock.text("name") == socket) return l;
            }
            return {};
        };
        // Walks upstream from a link, a few nodes deep, to the first image texture.
        std::function<Ref(const Ref&, int)> imageUpstream = [&](const Ref& link, int depth) -> Ref {
            Ref from = link.deref("fromnode", "bNode");
            if (!from) return {};
            if (from.text("idname") == "ShaderNodeTexImage") return from;
            if (depth >= 4) return {};
            for (const Ref& l : links) {
                Ref to = l.deref("tonode", "bNode");
                if (to && to.data() == from.data()) {
                    Ref found = imageUpstream(l, depth + 1);
                    if (found) return found;
                }
            }
            return {};
        };

        static const std::pair<const char*, const char*> shaders[] = {
            {"ShaderNodeBsdfPrincipled", "Base Color"},
            {"ShaderNodeBsdfDiffuse", "Color"},
            {"ShaderNodeEmission", "Color"},
            {"ShaderNodeBackground", "Color"},
        };
        for (const auto& [idname, socket] : shaders) {
            for (const Ref& node : nodes) {
                if (node.text("idname") != idname) continue;
                Ref link = linkInto(node.data(), socket);
                if (link) {
                    Ref img = imageUpstream(link, 0);
                    if (img) { out.texture = image(img.deref("id", "Image")); if (out.texture >= 0) return; }
                } else {
                    for (const Ref& s : node.list("inputs", "bNodeSocket")) {
                        if (s.text("name") != socket) continue;
                        Ref v = s.deref("default_value", "bNodeSocketValueRGBA");
                        if (v && v.has("value")) for (int k = 0; k < 4; k++) out.color[k] = v.real("value", k);
                    }
                    return;
                }
            }
        }
        // No recognised shader: any image texture in the tree.
        for (const Ref& node : nodes) {
            if (node.text("idname") == "ShaderNodeTexImage") {
                out.texture = image(node.deref("id", "Image"));
                if (out.texture >= 0) return;
            }
        }
    }

    int image(const Ref& ima) {
        if (!ima) return -1;
        auto it = images_.find(ima.data());
        if (it != images_.end()) return it->second;
        Ref packed = ima.deref("packedfile", "PackedFile");
        if (!packed) {
            std::vector<Ref> files = ima.list("packedfiles", "ImagePackedFile");
            if (!files.empty()) packed = files[0].deref("packedfile", "PackedFile");
        }
        int index = -1;
        if (packed) {
            int64_t size = packed.integer("size");
            const Blend::Block* b = packed.target(packed.pointer("data"));
            if (b && size > 0) index = addTexture(scene_, idName(ima), b->data, std::min<size_t>(b->len, size_t(size)));
        }
        return images_[ima.data()] = index;
    }

    Scene& scene_;
    std::unordered_map<const uint8_t*, int> byData_;
    std::unordered_map<const uint8_t*, int> images_;
};

// Material slot i of an object: the object's own when its slot is set to Object, else the mesh's.
Ref slotMaterial(const Ref& ob, const Ref& me, int i) {
    auto fromArray = [&](const Ref& owner, int count) -> Ref {
        if (i >= count) return {};
        const Blend::Block* b = owner.target(owner.pointer("mat"));
        size_t ps = owner.file()->ptr8() ? 8 : 4;
        if (!b || b->len < size_t(i + 1) * ps) return {};
        Ref arr(owner.file(), -1, b->data, b->data + b->len, owner.owner());
        return owner.at(arr.readPointer(b->data + size_t(i) * ps), "Material");
    };
    int obCount = int(ob.integer("totcol"));
    bool objectSlot = false;
    if (i < obCount) {
        if (const Blend::Block* bits = ob.target(ob.pointer("matbits"))) objectSlot = size_t(i) < bits->len && bits->data[i];
    }
    Ref m = objectSlot ? fromArray(ob, obCount) : fromArray(me, int(me.integer("totcol")));
    return m;
}

}  // namespace

std::shared_ptr<Scene> loadBlend(const std::string& path, std::string* error) {
    std::vector<uint8_t> bytes;
    {
        std::ifstream in(path, std::ios::binary);
        if (!in) { if (error) *error = "cannot read file"; return nullptr; }
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    Blend blend;
    if (!blend.open(std::move(bytes), error)) return nullptr;

    auto scene = std::make_shared<Scene>();
    resetBounds(*scene);
    Materials materials(*scene);
    int obStruct = blend.structOf("Object");

    for (int i = 0; i < int(blend.blocks().size()); i++) {
        const Blend::Block& b = blend.blocks()[size_t(i)];
        if (b.code != code4("OB\0\0")) continue;
        Ref ob(&blend, obStruct, b.data, b.data + b.len, i);
        if (ob.integer("type") != 1) continue;  // OB_MESH
        Ref me = ob.deref("data", "Mesh");
        MeshData data;
        if (!me || !readMesh(me, data)) continue;

        // Blender is Z up; the app is Y up.
        Mat4 world = worldMatrix(ob);
        size_t verts = data.positions.size() / 3;
        std::vector<float> pos(verts * 3);
        for (size_t v = 0; v < verts; v++) {
            float w[3];
            world.apply(&data.positions[v * 3], w);
            pos[v * 3] = w[0];
            pos[v * 3 + 1] = w[2];
            pos[v * 3 + 2] = -w[1];
        }

        int slots = std::max(int(ob.integer("totcol")), int(me.integer("totcol")));
        std::vector<int> slotIndex(size_t(std::max(slots, 1)), -1);
        for (int s = 0; s < slots; s++) slotIndex[size_t(s)] = materials.get(slotMaterial(ob, me, s));

        MeshBuilder builder(idName(ob));
        int faces = int(data.faceOffsets.size()) - 1;
        int corners = int(data.cornerVerts.size());
        for (size_t s = 0; s < slotIndex.size(); s++) {
            builder.beginPart(slotIndex[s]);
            for (int f = 0; f < faces; f++) {
                int mat = data.faceMaterials.empty() ? 0 : data.faceMaterials[size_t(f)];
                if (mat < 0 || mat >= int(slotIndex.size())) mat = 0;
                if (size_t(mat) != s) continue;
                int start = data.faceOffsets[size_t(f)];
                int end = data.faceOffsets[size_t(f) + 1];
                if (start < 0 || end > corners || end - start < 3) continue;
                auto corner = [&](int c) {
                    MeshBuilder::Corner k{};
                    int v = data.cornerVerts[size_t(c)];
                    if (v >= 0 && size_t(v) < verts) std::memcpy(k.p, &pos[size_t(v) * 3], 12);
                    if (!data.uvs.empty()) { k.uv[0] = data.uvs[size_t(c) * 2]; k.uv[1] = data.uvs[size_t(c) * 2 + 1]; }
                    return k;
                };
                MeshBuilder::Corner first = corner(start);
                for (int c = start + 1; c + 1 < end; c++) builder.addTriangle(first, corner(c), corner(c + 1), uint32_t(f));
            }
        }
        builder.finish(*scene);
    }

    if (scene->meshes.empty()) {
        if (error) *error = "no meshes";
        return nullptr;
    }
    return scene;
}

}  // namespace avi

namespace avi {

std::shared_ptr<Scene> loadModel(const std::string& path, std::string* error) {
    auto endsWith = [&](const char* ext) {
        size_t n = std::strlen(ext);
        if (path.size() < n) return false;
        for (size_t i = 0; i < n; i++)
            if (std::tolower(static_cast<unsigned char>(path[path.size() - n + i])) != ext[i]) return false;
        return true;
    };
    if (endsWith(".blend")) return loadBlend(path, error);
    if (endsWith("scene.bin")) return loadMavi(path, error);
    return loadFbx(path, error);
}

}  // namespace avi
