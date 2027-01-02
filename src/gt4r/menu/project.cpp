#include "gt4r/menu/project.h"
#include "formats/pcsx2_textures.h"

#include "formats/gs_memory.h"

#include <algorithm>
#include <exception>

namespace gt4r::menu {

std::vector<std::string> list_projects(const FolderLister& list) {
    std::vector<std::string> out;
    for (const std::string& e : list("projects/")) {
        if (e.empty() || e.back() != '/') continue;
        const std::string name = e.substr(0, e.size() - 1);
        const std::vector<std::string> inside = list("projects/" + e);
        if (std::find(inside.begin(), inside.end(), name + ".mproject") != inside.end()) out.push_back(name);
    }
    return out;
}

std::vector<std::string> project_languages(const FolderLister& list, const std::string& project) {
    std::vector<std::string> out;
    for (const std::string& e : list("projects/" + project + "/"))
        if (!e.empty() && e.back() == '/') out.push_back(e.substr(0, e.size() - 1));
    return out;
}

Project::Project(FileReader read, std::string name, std::string language)
    : read_(std::move(read)), name_(std::move(name)), language_(std::move(language)) {
    const std::optional<Bytes> layout = read_("projects/" + name_ + "/" + name_ + ".mproject");
    if (!layout) throw FormatError("no layout for project " + name_);
    layout_ = parse_layout(*layout);
    // The common text, then the project's own over it.
    for (const std::string& path : {"rtext/" + language_ + ".rt2", "projects/" + name_ + "/" + language_ + "/rtext.rt2"})
        if (const std::optional<Bytes> file = read_(path); file && TextTable::is_table(*file)) text_.merge(TextTable::parse(*file));
}

std::string Project::translate(const std::string& page, const std::string& key) const {
    if (const std::string* t = text_.find(module_name() + "::" + page, key)) return *t;
    return key;
}

// A page's pack read on a helper (Project::pack_of).
class PackJob : public HelperJob {
public:
    PackJob(FileReader read, std::string path)
        : HelperJob([this, read = std::move(read), path = std::move(path)] {
              try {
                  if (std::optional<Bytes> f = read(path); f && ImagePack::is_pack(*f)) file = std::move(*f), pack = ImagePack::parse(file);
              } catch (...) {
                  error = std::current_exception();
              }
              pictures_decoding().fetch_sub(1, std::memory_order_acq_rel);
          }) {}
    Bytes file; // once done(): the pack reads from it
    std::optional<ImagePack> pack;
    std::exception_ptr error; // (thrown where the pack is first used, as pack_of would have)
};

Project::Pack& Project::pack_of(const std::string& page, bool wait) {
    const auto it = packs_.find(page);
    if (it != packs_.end()) {
        if (wait) opened(it->second);
        return it->second;
    }
    Pack& p = packs_[page];
    const std::string path = "projects/" + name_ + "/" + language_ + "/" + page + ".gpb";
    if (!wait && helper_read_ && menu_helpers()) {
        pictures_decoding().fetch_add(1, std::memory_order_acq_rel);
        p.opening = std::make_shared<PackJob>(helper_read_, path);
        start_helper_job(p.opening);
        return p;
    }
    if (std::optional<Bytes> file = read_(path); file && ImagePack::is_pack(*file)) {
        p.file = std::move(*file);
        p.pack = ImagePack::parse(p.file);
    }
    return p;
}

void Project::opened(Pack& p) {
    if (!p.opening) return;
    const std::shared_ptr<PackJob> job = std::move(p.opening);
    job->finish();
    if (job->error) std::rethrow_exception(job->error);
    p.file = std::move(job->file); // (the pack's view of it moves with it)
    p.pack = std::move(job->pack);
}

namespace {

// A pack's picture file as image() decodes it (the same on any thread). Null when it gives none.
Project::Decoded decode_picture(Bytes data, bool face_alpha) {
    Project::Decoded out;
    try {
        if (!gt3r::Tex1::is_tex1(data)) return out;
        const gt3r::Tex1 set = gt3r::Tex1::parse(data);
        if (set.textures.empty()) return out;
        gt3r::GsMemory gs;
        set.upload(data, gs);
        if (auto replacement = gt3r::texture_pack::pcsx2_ui_picture(set, gs, 0)) {
            if (face_alpha)
                for (u32& c : replacement->rgba) c = (c & 0x00ffffffu) | ((c >> 24) * 63 / 128) << 24;
            out.place = PicturePlace::of_wide(*replacement, set, gs);
            out.image = std::make_unique<gt3r::Tex1::Image>(std::move(*replacement));
        } else {
            if (face_alpha) set.upload(Project::face_alpha(set, std::move(data)), gs);
            out.image = std::make_unique<gt3r::Tex1::Image>(set.decode(gs, 0));
        }
    } catch (const FormatError&) {
        out = {};
    }
    return out;
}

// The size decode_picture's picture has (its layout size: the first texture's region, a texture pack's picture's too), from
// the set's header: none where decode_picture gives none (the set unread, without textures, or its buffers not uploadable).
std::optional<std::pair<u32, u32>> picture_size(ByteSpan data) {
    try {
        if (!gt3r::Tex1::is_tex1(data)) return std::nullopt;
        const gt3r::Tex1 set = gt3r::Tex1::parse(data);
        if (set.textures.empty()) return std::nullopt;
        for (const gt3r::Tex1::Buffer& b : set.buffers) { // (what Tex1::upload and GsMemory::upload refuse)
            const u32 bits = gt3r::psm_bits(b.dpsm);
            const size_t bytes = size_t(b.width) * b.height * bits / 8;
            if (bits == 0 || b.offset > data.size() || data.size() - b.offset < bytes) return std::nullopt;
        }
        const gt3r::Tex1::Region r = set.region(0);
        return std::pair{r.width, r.height};
    } catch (const FormatError&) {
        return std::nullopt;
    }
}

} // namespace

// A picture decoded on a helper thread for a pack (Project::find).
class PictureJob : public HelperJob {
public:
    // `stored`: the entry as the pack stores it (unpacked here; one that does not unpack gives no picture, as find's read).
    PictureJob(Bytes stored, bool face_alpha)
        : HelperJob([this, stored = std::move(stored), face_alpha] {
              try {
                  decoded = decode_picture(ImagePack::unpacked(stored), face_alpha);
              } catch (...) { // (out of memory, say: no picture)
                  decoded = {};
              }
              pictures_decoding().fetch_sub(1, std::memory_order_acq_rel);
          }) {}
    Project::Decoded decoded; // once done()
};

Project::Pack::~Pack() {
    for (auto& [key, job] : decoding)
        if (job->cancel()) pictures_decoding().fetch_sub(1, std::memory_order_acq_rel);
    if (opening && opening->cancel()) pictures_decoding().fetch_sub(1, std::memory_order_acq_rel);
    else if (opening) opening->finish(); // (reading the disc: done before the project goes)
}

Project::Found Project::find(Pack& p, const std::string& path, bool face, bool wait, const gt3r::Tex1::Image*& out) {
    out = nullptr;
    if (p.opening) {
        if (!wait && !p.opening->done()) return Found::Later;
        opened(p);
    }
    if (!p.pack) return Found::None;
    const std::string key = face ? path + "|face" : path;
    if (const auto it = p.images.find(key); it != p.images.end()) return (out = it->second.get()) ? Found::Picture : Found::None;
    const ImagePack::Entry* e = p.pack->find(path);
    if (!e) return Found::None;
    Decoded d;
    if (const auto job = p.decoding.find(key); job != p.decoding.end()) {
        if (!job->second->done()) {
            if (!wait) return Found::Later;
            job->second->finish();
        }
        d = std::move(job->second->decoded);
        p.decoding.erase(job);
    } else if (!wait && menu_helpers()) {
        pictures_decoding().fetch_add(1, std::memory_order_acq_rel);
        const ByteSpan stored = p.pack->stored(*e);
        auto job = std::make_shared<PictureJob>(Bytes(stored.begin(), stored.end()), face);
        p.decoding.emplace(key, job);
        start_helper_job(std::move(job));
        return Found::Later;
    } else {
        Bytes data;
        try {
            data = p.pack->read(*e);
        } catch (const FormatError&) {
            p.images[key] = nullptr;
            return Found::None;
        }
        d = decode_picture(std::move(data), face);
    }
    std::unique_ptr<gt3r::Tex1::Image>& slot = p.images[key];
    slot = std::move(d.image);
    if (slot && d.place) p.places.emplace(slot.get(), *d.place);
    return (out = slot.get()) ? Found::Picture : Found::None;
}

Bytes Project::face_alpha(const gt3r::Tex1& set, Bytes data) {
    for (const gt3r::Tex1::Buffer& b : set.buffers) {
        if (b.dpsm != 0) continue; // (32-bit colors: a palette's, or a picture's own)
        bool colors = false;
        for (const gt3r::Tex1::Texture& t : set.textures) colors = colors || t.tex0.cbp == b.dbp || (t.tex0.tbp == b.dbp && t.tex0.psm == 0);
        if (!colors) continue;
        for (u64 k = 0, n = u64(b.width) * b.height; k < n && b.offset + k * 4 + 3 < data.size(); ++k) data[b.offset + k * 4 + 3] = u8(u32(data[b.offset + k * 4 + 3]) * 63 >> 7);
    }
    return data;
}

const gt3r::Tex1::Image* Project::image(const std::string& page, const std::string& path, bool plain, bool wait, bool* later) {
    const bool face = face_alpha_ && !plain;
    const gt3r::Tex1::Image* image = nullptr;
    Found f = find(pack_of(page, wait), path, face, wait, image);
    for (auto it = extra_.begin(); f == Found::None && it != extra_.end(); ++it) f = find(it->second, path, face, wait, image);
    if (later) *later = f == Found::Later;
    return image;
}

std::optional<std::pair<u32, u32>> Project::image_size(const std::string& page, const std::string& path) {
    const auto size = [](const gt3r::Tex1::Image* i) { return std::pair{i->layout_width(), i->layout_height()}; };
    if (!menu_helpers()) {
        const gt3r::Tex1::Image* i = image(page, path);
        return i ? std::optional(size(i)) : std::nullopt;
    }
    // (Each pack in image()'s order: the first whose picture decodes gives it. The picture is decoded on a helper meanwhile,
    // for the page to draw.)
    const bool face = face_alpha_;
    const auto from = [&](Pack& p) -> std::optional<std::pair<u32, u32>> {
        const gt3r::Tex1::Image* i = nullptr;
        const Found f = find(p, path, face, false, i);
        if (f == Found::Picture) return size(i);
        if (f == Found::None) return std::nullopt;
        try {
            return picture_size(p.pack->read(*p.pack->find(path)));
        } catch (const FormatError&) {
            return std::nullopt;
        }
    };
    if (auto s = from(pack_of(page))) return s;
    for (auto& [name, extra] : extra_)
        if (auto s = from(extra)) return s;
    return std::nullopt;
}

const PicturePlace* Project::place(const gt3r::Tex1::Image* picture) const {
    for (const auto* packs : {&packs_, &extra_})
        for (const auto& [name, p] : *packs)
            if (const auto it = p.places.find(picture); it != p.places.end()) return &it->second;
    return nullptr;
}

std::optional<Bytes> Project::entry(const std::string& page, const std::string& path) {
    auto from = [&path](const std::optional<ImagePack>& pack) -> std::optional<Bytes> {
        if (!pack) return std::nullopt;
        const ImagePack::Entry* e = pack->find(path);
        if (!e) return std::nullopt;
        return pack->read(*e);
    };
    if (std::optional<Bytes> b = from(pack_of(page).pack)) return b;
    for (auto& [name, extra] : extra_)
        if (std::optional<Bytes> b = from(extra.pack)) return b;
    return std::nullopt;
}

bool Project::has_entry(const std::string& page, const std::string& path) {
    if (!page.empty()) pack_of(page);
    for (auto& [name, p] : packs_) opened(p); // (being read on a helper)
    for (const auto* packs : {&packs_, &extra_})
        for (const auto& [name, p] : *packs)
            if (p.pack && p.pack->find(path)) return true;
    return false;
}

bool Project::load_pack(const std::string& folder, const std::string& name) {
    if (extra_.count(name)) return true;
    std::string dir = folder;
    while (!dir.empty() && dir[0] == '/') dir.erase(0, 1);
    std::optional<Bytes> file = read_(dir + "/" + language_ + "/" + name + ".gpb");
    if (!file || !ImagePack::is_pack(*file)) return false;
    Pack& p = extra_[name];
    p.file = std::move(*file);
    p.pack = ImagePack::parse(p.file);
    return true;
}

void Project::unload_pack(const std::string& name) {
    if (extra_.erase(name)) freed_.fetch_add(1, std::memory_order_relaxed);
}

} // namespace gt4r::menu
