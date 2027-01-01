#pragma once

// A menu project's layout (.mproject, and the widget files .mwidget): text, a tree of widgets
// with their properties; docs/formats/menu.md.
//
//   RootWindow {
//     name string {"LanguageRoot"}
//     children [2] {
//       ImageFace { name string {"bg"}  image_path string {"image/boot/lang_bg_4.png"} }
//       TextFace { geometry rectangle {0 0 640 56}  text_color RGBA {154 154 161 255} ... }
//     }
//   }

#include "gt4r/base/types.h"

#include <array>
#include <atomic>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gt4r::menu {

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
};
struct Rgba {
    u8 r = 255, g = 255, b = 255, a = 255;
};

struct Widget;

// A property's value: `digit {1}`, `rectangle {0 0 640 56}`, `string {"bg"}`, or a list
// (`color [1] { RGBA {0 0 0 255} }`, `children [2] { ... }`).
struct Property {
    std::string name;
    std::string type;                // "digit", "string", "rectangle", "RGBA", ...; empty for a list
    std::vector<std::string> values; // a value's items as written (a string without its quotes)
    std::vector<Property> items;     // a list's values
    std::vector<Widget> widgets;     // a list's widgets
    bool is_list = false;
};

// A widget's properties in the layout's order, with two notes about them for the pages, which ask every widget for dozens of
// names each frame:
//   - the names' bits: a name no property has is mostly answered without walking them (may_have);
//   - a stamp, new whenever the properties may have changed: two lists with the same stamp hold the same (a copy keeps its
//     source's), so what was read from them can be kept by it.
// Both are let go by every member that lets the properties be changed. So change a property at once, through the Property&
// or the iterator just taken: one kept and written through later changes them unseen.
class Properties {
public:
    using List = std::vector<Property>;
    Properties() = default;
    Properties(std::initializer_list<Property> l) : list_(l) {}
    Properties& operator=(std::initializer_list<Property> l) {
        list_ = l, touch();
        return *this;
    }

    List::const_iterator begin() const { return list_.begin(); }
    List::const_iterator end() const { return list_.end(); }
    const Property& back() const { return list_.back(); }
    size_t size() const { return list_.size(); }
    bool empty() const { return list_.empty(); }

    List::iterator begin() { return touch(), list_.begin(); }
    List::iterator end() { return touch(), list_.end(); }
    Property& back() { return touch(), list_.back(); }
    void push_back(const Property& p) { touch(), list_.push_back(p); }
    void push_back(Property&& p) { touch(), list_.push_back(std::move(p)); }
    List::iterator erase(List::const_iterator from, List::const_iterator to) { return touch(), list_.erase(from, to); }
    template <class Pred>
    size_t erase_if(Pred pred) { return touch(), std::erase_if(list_, pred); }

    // False only when no property has the name.
    bool may_have(std::string_view name) const {
        if (!made_) make_bits();
        const u32 bit = bit_of(name);
        return (bits_[bit >> 5] >> (bit & 31) & 1) != 0;
    }
    u64 stamp() const { return stamp_; }

private:
    // One of 64 bits by the name's length and its first, middle and last letters.
    static u32 bit_of(std::string_view n) {
        if (n.empty()) return 0;
        const u32 h = u32(n.size()) + u8(n.front()) * 33u + u8(n[n.size() / 2]) * 1089u + u8(n.back()) * 35937u;
        return h * 2654435761u >> 26;
    }
    void make_bits() const;
    static u64 next_stamp() {
        static std::atomic<u64> made{0};
        return made.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    void touch() { made_ = false, stamp_ = next_stamp(); }

    List list_;
    mutable u32 bits_[2] = {0, 0};
    mutable bool made_ = false;
    u64 stamp_ = next_stamp();
};

struct Widget {
    std::string type; // "RootWindow", "TextFace"
    // A copy of a part of the project's shared panels (written 'SetupPanel::Slider' in the type's place): the part's path. The
    // type and the properties it does not give itself are the part's.
    std::string prototype;
    Properties properties;
    std::array<u32, 4> chip{};

    const Property* find(std::string_view name) const;
    std::string name() const { return text("name"); }
    std::string text(std::string_view property, std::string_view fallback = {}) const;
    float number(std::string_view property, float fallback = 0) const;
    bool has(std::string_view property) const { return find(property) != nullptr; }
    std::optional<Rect> rect(std::string_view property) const;
    std::optional<Rgba> color(std::string_view property) const; // an RGBA value
    std::vector<Rgba> colors(std::string_view property) const;  // a list of them (a face's "color")
    const std::vector<Widget>& children() const;
    // A child by name; a path's parts by "/" or "::" ("Title/label").
    const Widget* child(std::string_view path) const;
    size_t count() const; // itself and every widget below
};

// A value's number as strtof reads it (integers without it: layout.cpp).
float to_float(const std::string& s);

// Throws FormatError.
Widget parse_layout(std::string_view text);
inline Widget parse_layout(ByteSpan file) { return parse_layout(std::string_view(reinterpret_cast<const char*>(file.data()), file.size())); }

} // namespace gt4r::menu
