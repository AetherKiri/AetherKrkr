#pragma once

#include "ncbind.hpp"
#include "tjsDictionary.h"
#include <algorithm>
#include <string>
#include <vector>

namespace krkr::textrender {

using String = std::basic_string<tjs_char>;

// KAG's PreRenderFontEx associates virtual names with an ordered face list.
// Use the same list for measuring advances and for the script's draw calls.
inline String ResolveFace(const String &face) {
  if (face.empty() || face == TJS_W("user")) return face;
  auto *global = TVPGetScriptDispatch();
  if (!global) return face;
  tTJSVariant object(global);
  global->Release();
  for (const auto *name : {TJS_W("PreRenderFontEx"), TJS_W("PreRenderFontInfo"),
                           face.c_str(), TJS_W("realFace")}) {
    if (object.Type() != tvtObject) return face;
    auto *dict = object.AsObjectNoAddRef();
    tTJSVariant value;
    if (!dict || TJS_FAILED(dict->PropGet(TJS_IGNOREPROP, name, nullptr,
                                         &value, dict))) return face;
    object = value;
  }
  if (object.Type() != tvtString || !object.GetString() || !*object.GetString())
    return face;
  return object.GetString();
}

inline bool IsWordCharacter(tjs_char ch) {
  return (ch > ' ' && ch <= '~') || ch == 0x2019 || ch == 0x2018 ||
         ch == 0x201c || ch == 0x201d;
}

inline int AlignedOrigin(int origin, int extent, int size, int align) {
  if (align < 0 || extent <= size) return origin;
  return origin + (align == 0 ? (extent - size) / 2 : extent - size);
}

class Links {
  struct Box {
    int left, top, right, bottom;
    bool contains(int x, int y) const {
      return left <= x && x < right && top <= y && y < bottom;
    }
  };
  struct Link {
    String name;
    std::vector<Box> boxes;
  };
  std::vector<Link> links;

  static tTJSVariant array() {
    auto *a = TJSCreateArrayObject();
    tTJSVariant value(a, a);
    a->Release();
    return value;
  }

public:
  // Build hit areas from the final aligned positions. Scripts offset the
  // returned dictionaries in place, so never hand out cached TJS objects.
  template <typename Characters>
  void layout(const Characters &characters) {
    links.clear();
    Link *current = nullptr;
    for (const auto &ch : characters) {
      if (ch.link.empty()) {
        current = nullptr;
        continue;
      }
      if (!current || current->name != ch.link) {
        links.push_back({ch.link, {}});
        current = &links.back();
      }
      auto &boxes = current->boxes;
      if (boxes.empty() || boxes.back().top != ch.y || ch.x < boxes.back().left) {
        boxes.push_back({ch.x, ch.y, ch.x + ch.cw, ch.y + ch.size});
      } else {
        boxes.back().right = std::max(boxes.back().right, ch.x + ch.cw);
        boxes.back().bottom = std::max(boxes.back().bottom, ch.y + ch.size);
      }
    }
  }

  tTJSVariant names() const {
    auto result = array();
    auto *a = result.AsObjectNoAddRef();
    int i = 0;
    for (const auto &link : links) {
      tTJSVariant name(link.name.c_str());
      a->PropSetByNum(TJS_MEMBERENSURE, i++, &name, a);
    }
    return result;
  }

  tTJSVariant rects(int index) const {
    auto result = array();
    if (index < 0 || size_t(index) >= links.size()) return result;
    auto *a = result.AsObjectNoAddRef();
    int i = 0;
    for (const auto &box : links[index].boxes) {
      auto *dict = TJSCreateDictionaryObject();
      tTJSVariant rect(dict, dict);
      dict->Release();
      const auto put = [dict](const tjs_char *key, tTJSVariant value) {
        dict->PropSet(TJS_MEMBERENSURE, key, nullptr, &value, dict);
      };
      put(TJS_W("left"), box.left);
      put(TJS_W("top"), box.top);
      put(TJS_W("width"), box.right - box.left);
      put(TJS_W("height"), box.bottom - box.top);
      a->PropSetByNum(TJS_MEMBERENSURE, i++, &rect, a);
    }
    return result;
  }

  bool contains(int index, int x, int y) const {
    if (index < 0 || size_t(index) >= links.size()) return false;
    for (const auto &box : links[index].boxes)
      if (box.contains(x, y)) return true;
    return false;
  }

  int at(int x, int y) const {
    for (size_t i = 0; i < links.size(); ++i)
      if (contains(static_cast<int>(i), x, y)) return static_cast<int>(i);
    return -1;
  }
};

} // namespace krkr::textrender
