#pragma once

// A menu project as the game's files give it: the layout (projects/<name>/<name>.mproject),
// each page's pictures (projects/<name>/<language>/<Page>.gpb) and the text
// (projects/<name>/<language>/rtext.rt2 over rtext/<language>.rt2); docs/formats/menu.md.

#include "formats/tex1.h"
#include "gt4r/menu/image_pack.h"
#include "gt4r/menu/layout.h"
#include "gt4r/menu/picture_place.h"
#include "gt4r/menu/text_table.h"
#include "gt4r/menu/helper_threads.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace gt4r::menu {

// A file of the disc by its path; nothing when it is not there.
using FileReader = std::function<std::optional<Bytes>(const std::string& path)>;
// A folder's entries (folders end in "/").
using FolderLister = std::function<std::vector<std::string>(const std::string& folder)>;

// The projects of a disc: "boot", "arcade", "gtmode", ...
std::vector<std::string> list_projects(const FolderLister& list);
// The language folders a project has ("US"; Prologue: "JP", "TW").
std::vector<std::string> project_languages(const FolderLister& list, const std::string& project);

class PictureJob;
class PackJob;

class Project {
public:
    // Throws FormatError when the layout is missing or does not read.
    Project(FileReader read, std::string name, std::string language);

    const std::string& name() const { return name_; }         // "boot"
    // This project's number among those made in the run: none made later has it (a cache of what its fonts and pictures give
    // stays its own, whatever address a later project takes).
    u64 serial() const { return serial_; }
    const std::string& language() const { return language_; } // "US"
    const Widget& layout() const { return layout_; }          // the "Project" widget
    std::string module_name() const { return layout_.name(); } // "BootProject"
    // Its pages: the root windows.
    const std::vector<Widget>& pages() const { return layout_.children(); }
    const TextTable& text() const { return text_; }
    // Another text for a key the table has.
    void reword(const std::string& page, const std::string& key, const std::string& text) { text_.reword(page, key, text); }

    // A widget's text for a key: the page's own ("BootProject::LanguageRoot"), else the key.
    std::string translate(const std::string& page, const std::string& key) const;
    // A page's picture by the name a widget gives ("image/boot/lang_bg_4.png"): the page's pack's, else one the scripts
    // loaded (load_pack); null when none has it. Decoded once. `plain`: with its alpha as it is stored, else as a picture
    // face draws it, which in Prologue is another scale (face_alpha).
    // `wait` false (a page drawn out of sight, menu_helpers()): a picture not decoded yet is decoded on a helper thread and
    // null until it is (`later` set; pictures_loading()).
    const gt3r::Tex1::Image* image(const std::string& page, const std::string& path, bool plain = false, bool wait = true, bool* later = nullptr);
    // The size a picture image() gives would have (its layout_width and layout_height), from its header: none when image()
    // gives none. With menu_helpers() the picture is decoded on a helper meanwhile (not here); else as image() does.
    std::optional<std::pair<u32, u32>> image_size(const std::string& page, const std::string& path);
    // Pictures image() was asked for without waiting that the helpers have not finished (any project's).
    static bool pictures_loading() { return pictures_decoding().load(std::memory_order_acquire) != 0; }
    // Where the art of a picture `image` gave lies, against the disc's; null when it is not a texture pack's, drawn for a 16:9 TV.
    const PicturePlace* place(const gt3r::Tex1::Image* picture) const;
    // Prologue's picture faces draw in a vertex alpha of 63 (0x2B4BA8: half the color's alpha, halved again by 0x1D7240): their
    // pictures keep alpha as 0 .. 255, where the others' 128 is whole.
    void set_face_alpha(bool on) { face_alpha_ = on; }
    static Bytes face_alpha(const gt3r::Tex1& set, Bytes data);
    // Any other file of a page's pack by its name (a model face's "image/gtmode/map/panel_x.mdl"),
    // unpacked; nothing when the page's packs have none.
    std::optional<Bytes> entry(const std::string& page, const std::string& path);
    // Whether the pack of `page`, one loaded since, or one of the packs the scripts loaded has the entry.
    bool has_entry(const std::string& page, const std::string& path);
    // More pictures a script loads for a page while it shows (`context.loadGpb(folder, name)`:
    // <folder>/<language>/<name>.gpb): looked in after the page's own. False when the file is
    // not there.
    bool load_pack(const std::string& folder, const std::string& name);
    void unload_pack(const std::string& name);
    // A reader of the disc's files any thread may call (RuntimeConfig::helper_reader): with menu_helpers(), a page's pack is
    // read on a helper when a page drawn out of sight first asks for a picture of it.
    void set_helper_reader(FileReader read) { helper_read_ = std::move(read); }
    // How often any project has let pictures go (a pack unloaded, a project ended): while it stays the same, every address
    // `image` has given still holds that picture, so what was worked out from one can be kept by its address.
    static u64 pictures_freed() { return freed_.load(std::memory_order_relaxed); }

    // A picture decoded (on a helper thread or not): null when the file does not give one.
    struct Decoded {
        std::unique_ptr<gt3r::Tex1::Image> image;
        std::optional<PicturePlace> place;
    };

private:
    static inline std::atomic<u64> freed_{0};
    struct Ended { // (a member, not a destructor of the project's own: the project stays movable)
        ~Ended() { freed_.fetch_add(1, std::memory_order_relaxed); }
    } ended_;
    static inline u64 made_ = 0;
    u64 serial_ = ++made_;
    struct Pack {
        Bytes file;
        std::optional<ImagePack> pack;
        std::map<std::string, std::unique_ptr<gt3r::Tex1::Image>> images;
        std::unordered_map<const gt3r::Tex1::Image*, PicturePlace> places; // of the texture packs' among them
        std::map<std::string, std::shared_ptr<PictureJob>> decoding; // by images' key: on the helpers
        std::shared_ptr<PackJob> opening; // the file being read on a helper (pack_of)
        ~Pack();
        Pack() = default;
        Pack(Pack&&) = default;
        Pack& operator=(Pack&&) = default;
    };
    friend class PictureJob;
    friend class PackJob;
    enum class Found { None, Picture, Later };
    Found find(Pack& p, const std::string& path, bool face, bool wait, const gt3r::Tex1::Image*& out);
    // A page's pack: read here, or with `wait` false on a helper (its `opening`; find() says Later until it is read).
    Pack& pack_of(const std::string& page, bool wait = true);
    void opened(Pack& p); // (waited for when it is being read)

    bool face_alpha_ = false;
    FileReader read_, helper_read_;
    std::string name_, language_;
    Widget layout_;
    TextTable text_;
    std::map<std::string, Pack> packs_;
    std::map<std::string, Pack> extra_; // by the name a script gave
};

} // namespace gt4r::menu
