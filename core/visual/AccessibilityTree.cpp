#include "AccessibilityTree.h"

#include <unordered_set>
#include <vector>

#include "HostWindow.h"
#include "LayerIntf.h"
#include "LayerManager.h"
#include "WindowImpl.h"
#include "tjsArray.h"

namespace {

void AppendJsonString(std::string &out, const std::string &value) {
    static constexpr char hex[] = "0123456789abcdef";
    out.push_back('"');
    for(unsigned char c : value) {
        switch(c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if(c < 0x20) {
                out += "\\u00";
                out.push_back(hex[c >> 4]);
                out.push_back(hex[c & 0x0f]);
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

bool TryGetOwnerProp(tTJSNI_BaseLayer *layer, const tjs_char *name,
                     tTJSVariant &out) {
    if(!layer || !name)
        return false;
    iTJSDispatch2 *owner = layer->GetOwnerNoAddRef();
    if(!owner)
        return false;
    try {
        if(TJS_FAILED(owner->PropGet(TJS_MEMBERMUSTEXIST, name, nullptr, &out,
                                     owner))) {
            return false;
        }
        return out.Type() != tvtVoid;
    } catch(...) {
        return false;
    }
}

bool TryGetOwnerString(tTJSNI_BaseLayer *layer, const tjs_char *name,
                       std::string &out) {
    tTJSVariant value;
    if(!TryGetOwnerProp(layer, name, value))
        return false;
    if(value.Type() != tvtString)
        return false;
    out = ttstr(value).AsStdString();
    return !out.empty();
}

bool IsOwnerPropTruthy(tTJSNI_BaseLayer *layer, const tjs_char *name) {
    tTJSVariant value;
    if(!TryGetOwnerProp(layer, name, value))
        return false;
    try {
        return value.operator bool();
    } catch(...) {
        return false;
    }
}

bool TryGetOwnerStatesJson(tTJSNI_BaseLayer *layer, std::string &jsonOut) {
    tTJSVariant value;
    if(!TryGetOwnerProp(layer, TJS_W("a11yStates"), value))
        return false;
    if(value.Type() == tvtString) {
        const std::string text = ttstr(value).AsStdString();
        if(text.empty())
            return false;
        AppendJsonString(jsonOut, text);
        return true;
    }
    if(value.Type() == tvtObject) {
        iTJSDispatch2 *dsp = value.AsObjectNoAddRef();
        if(!dsp)
            return false;
        tTJSVariant countVar;
        if(TJS_FAILED(dsp->PropGet(TJS_MEMBERMUSTEXIST, TJS_W("count"), nullptr,
                                   &countVar, dsp)) ||
           countVar.Type() != tvtInteger) {
            return false;
        }
        const auto count = static_cast<tjs_int>(countVar.AsInteger());
        jsonOut.push_back('[');
        bool first = true;
        for(tjs_int i = 0; i < count; ++i) {
            tTJSVariant item;
            if(TJS_FAILED(dsp->PropGetByNum(0, i, &item, dsp)) ||
               item.Type() == tvtVoid) {
                continue;
            }
            if(!first)
                jsonOut.push_back(',');
            first = false;
            AppendJsonString(jsonOut, ttstr(item).AsStdString());
        }
        jsonOut.push_back(']');
        return true;
    }
    return false;
}

struct Node {
    tTJSNI_BaseLayer *layer;
    std::string id;
    std::string parent;
    std::vector<std::string> children;
};

void Collect(tTJSNI_BaseLayer *layer, const std::string &parent,
             const std::unordered_set<tTJSNI_BaseLayer *> &live,
             std::unordered_set<tTJSNI_BaseLayer *> &seen,
             const TVPLayerA11yOptions &options,
             bool skipA11yHidden,
             std::vector<Node> &nodes) {
    if(!layer || live.find(layer) == live.end() || !seen.insert(layer).second)
        return;
    if(skipA11yHidden && IsOwnerPropTruthy(layer, TJS_W("a11yHidden")))
        return;
    if(!options.includeHidden && !parent.empty() && !layer->GetVisible())
        return;

    Node node{layer, "n" + std::to_string(nodes.size() + 1), parent, {}};
    const std::size_t parent_index = nodes.size();
    const std::string id = node.id;
    nodes.push_back(std::move(node));
    const tjs_int count = layer->GetCount();
    for(tjs_int i = 0; i < count; ++i) {
        tTJSNI_BaseLayer *child = layer->GetChildren(i);
        if(!child || live.find(child) == live.end() ||
           seen.find(child) != seen.end()) {
            continue;
        }
        const std::size_t before = nodes.size();
        Collect(child, id, live, seen, options, skipA11yHidden, nodes);
        if(nodes.size() > before)
            nodes[parent_index].children.push_back(nodes[before].id);
    }
}

std::vector<Node> CollectLiveNodes(tTVPLayerManager *manager,
                                   const TVPLayerA11yOptions &options,
                                   bool skipA11yHidden) {
    std::vector<Node> nodes;
    if(!manager)
        return nodes;
    tTJSNI_BaseLayer *primary = manager->GetPrimaryLayer();
    if(!primary)
        return nodes;

    std::unordered_set<tTJSNI_BaseLayer *> live;
    for(tTJSNI_BaseLayer *layer : manager->GetAllNodes()) {
        if(layer)
            live.insert(layer);
    }
    std::unordered_set<tTJSNI_BaseLayer *> seen;
    Collect(primary, {}, live, seen, options, skipA11yHidden, nodes);
    return nodes;
}

} // namespace

std::string TVPBuildLayerAccessibilityTreeJson(tTVPLayerManager *manager) {
    return TVPBuildLayerAccessibilityTreeJson(manager, TVPLayerA11yOptions{});
}

std::string TVPBuildLayerAccessibilityTreeJson(
    tTVPLayerManager *manager, const TVPLayerA11yOptions &options) {
    const std::vector<Node> nodes = CollectLiveNodes(manager, options, true);
    if(nodes.empty())
        return "{\"root\":null,\"nodes\":[]}";

    tTJSNI_BaseLayer *focusedLayer = manager->GetFocusedLayer();

    std::string out = "{\"root\":";
    AppendJsonString(out, nodes.front().id);
    out += ",\"nodes\":[";
    for(std::size_t i = 0; i < nodes.size(); ++i) {
        if(i)
            out.push_back(',');
        const Node &node = nodes[i];
        tTJSNI_BaseLayer *layer = node.layer;
        const bool action = layer->GetActionOwnerNoAddRef().Object != nullptr;
        const bool focusable = layer->GetFocusable();
        const bool focused = (focusedLayer == layer);
        const std::string name = layer->GetName().AsStdString();
        const std::string hint = layer->GetHint().AsStdString();

        std::string customName;
        std::string customRole;
        std::string customValue;
        std::string customDescription;
        std::string customStatesJson;
        const bool hasCustomName =
            TryGetOwnerString(layer, TJS_W("a11yName"), customName);
        const bool hasCustomRole =
            TryGetOwnerString(layer, TJS_W("a11yRole"), customRole);
        const bool hasCustomValue =
            TryGetOwnerString(layer, TJS_W("a11yValue"), customValue);
        const bool hasCustomDescription = TryGetOwnerString(
            layer, TJS_W("a11yDescription"), customDescription);
        const bool hasCustomStates =
            TryGetOwnerStatesJson(layer, customStatesJson);

        const std::string label =
            hasCustomName ? customName : (!hint.empty() ? hint : name);
        const std::string role =
            hasCustomRole
                ? customRole
                : (i == 0
                       ? "window"
                       : (action || (focusable && layer->GetJoinFocusChain()))
                             ? "button"
                             : layer->GetHasImage() ? "image" : "container");

        out += "{\"id\":";
        AppendJsonString(out, node.id);
        out += ",\"parent\":";
        if(node.parent.empty())
            out += "null";
        else
            AppendJsonString(out, node.parent);
        out += ",\"children\":[";
        for(std::size_t j = 0; j < node.children.size(); ++j) {
            if(j)
                out.push_back(',');
            AppendJsonString(out, node.children[j]);
        }
        out += "],\"role\":";
        AppendJsonString(out, role);
        out += ",\"label\":";
        AppendJsonString(out, label);
        out += ",\"name\":";
        AppendJsonString(out, name);
        out += ",\"hint\":";
        AppendJsonString(out, hint);
        out += ",\"focusable\":";
        out += focusable ? "true" : "false";
        out += ",\"focused\":";
        out += focused ? "true" : "false";
        if(hasCustomValue) {
            out += ",\"a11yValue\":";
            AppendJsonString(out, customValue);
        }
        if(hasCustomDescription) {
            out += ",\"a11yDescription\":";
            AppendJsonString(out, customDescription);
        }
        if(hasCustomStates) {
            out += ",\"a11yStates\":";
            out += customStatesJson;
        }
        out += ",\"bounds\":{\"x\":" + std::to_string(layer->GetLeft()) +
               ",\"y\":" + std::to_string(layer->GetTop()) +
               ",\"width\":" + std::to_string(layer->GetWidth()) +
               ",\"height\":" + std::to_string(layer->GetHeight()) +
               "},\"visible\":";
        out += layer->GetVisible() ? "true" : "false";
        out += ",\"enabled\":";
        out += layer->GetEnabled() ? "true" : "false";
        out += ",\"actionOwner\":";
        out += action ? "true}" : "false}";
    }
    out += "]}";
    return out;
}

bool TVPPerformLayerA11yAction(tTVPLayerManager *manager,
                               const std::string &nodeId,
                               const std::string &action,
                               const std::string &arg,
                               std::string &errorOut) {
    errorOut.clear();
    if(!manager) {
        errorOut = "layer manager is unavailable";
        return false;
    }
    if(nodeId.empty()) {
        errorOut = "node_id must not be empty";
        return false;
    }
    if(action != "click" && action != "focus" && action != "increment" &&
       action != "decrement" && action != "set_value") {
        errorOut = "unsupported accessibility action: " + action;
        return false;
    }

    const std::vector<Node> nodes =
        CollectLiveNodes(manager, TVPLayerA11yOptions{true}, true);
    tTJSNI_BaseLayer *target = nullptr;
    for(const Node &node : nodes) {
        const std::string layerName = node.layer->GetName().AsStdString();
        if(node.id == nodeId ||
           (!layerName.empty() &&
            (nodeId == layerName || nodeId == "layer:" + layerName))) {
            target = node.layer;
            break;
        }
    }
    if(!target) {
        errorOut = "accessibility node not found: " + nodeId;
        return false;
    }
    if(!target->GetVisible()) {
        errorOut = "accessibility node is not visible: " + nodeId;
        return false;
    }
    if(!target->GetEnabled()) {
        errorOut = "accessibility node is disabled: " + nodeId;
        return false;
    }

    iTJSDispatch2 *owner = target->GetOwnerNoAddRef();
    if(owner) {
        tTJSVariant handler;
        if(TJS_SUCCEEDED(owner->PropGet(TJS_MEMBERMUSTEXIST,
                                        TJS_W("onA11yAction"), nullptr,
                                        &handler, owner)) &&
           handler.Type() == tvtObject && handler.AsObjectNoAddRef()) {
            tTJSVariant actionVar(action);
            tTJSVariant argVar(arg);
            tTJSVariant *params[] = {&actionVar, &argVar};
            tTJSVariant result;
            const tjs_error hr = owner->FuncCall(
                0, TJS_W("onA11yAction"), nullptr, &result, 2, params, owner);
            if(TJS_SUCCEEDED(hr) && result.Type() != tvtVoid &&
               result.operator bool()) {
                return true;
            }
        }
    }

    if(action == "focus") {
        if(target->SetFocus(true) || manager->GetFocusedLayer() == target)
            return true;
        errorOut = "accessibility node cannot receive focus: " + nodeId;
        return false;
    }

    if(action == "click") {
        if(target->GetFocusable())
            target->SetFocus(true);
        if(owner) {
            tTJSVariant clickHandler;
            if(TJS_SUCCEEDED(owner->PropGet(TJS_MEMBERMUSTEXIST,
                                            TJS_W("onClick"), nullptr,
                                            &clickHandler, owner)) &&
               clickHandler.Type() == tvtObject &&
               clickHandler.AsObjectNoAddRef()) {
                tTJSVariant xVar(static_cast<tjs_int>(target->GetWidth() / 2));
                tTJSVariant yVar(static_cast<tjs_int>(target->GetHeight() / 2));
                tTJSVariant *params[] = {&xVar, &yVar};
                tTJSVariant result;
                const tjs_error hr = owner->FuncCall(
                    0, TJS_W("onClick"), nullptr, &result, 2, params, owner);
                if(TJS_SUCCEEDED(hr))
                    return true;
            }
        }
        if(target->GetFocusable()) {
            if(tTJSNI_Window *win = TVPGetHostWindow()) {
                win->OnKeyDown(0x0D, 0);
                win->OnKeyUp(0x0D, 0);
                return true;
            }
        }
        errorOut = "accessibility node has no click handler: " + nodeId;
        return false;
    }

    errorOut = "accessibility action '" + action +
               "' requires onA11yAction on node: " + nodeId;
    return false;
}
