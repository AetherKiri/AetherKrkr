#include "AccessibilityTree.h"

#include <unordered_set>
#include <vector>

#include "LayerIntf.h"
#include "LayerManager.h"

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

struct Node {
    tTJSNI_BaseLayer *layer;
    std::string id;
    std::string parent;
    std::vector<std::string> children;
};

void Collect(tTJSNI_BaseLayer *layer, const std::string &parent,
             const std::unordered_set<tTJSNI_BaseLayer *> &live,
             std::unordered_set<tTJSNI_BaseLayer *> &seen,
             std::vector<Node> &nodes) {
    if(!layer || live.find(layer) == live.end() || !seen.insert(layer).second)
        return;
    Node node{layer, "n" + std::to_string(nodes.size() + 1), parent, {}};
    const std::size_t parent_index = nodes.size();
    const std::string id = node.id;
    nodes.push_back(std::move(node));
    const tjs_int count = layer->GetCount();
    for(tjs_int i = 0; i < count; ++i) {
        tTJSNI_BaseLayer *child = layer->GetChildren(i);
        if(!child || live.find(child) == live.end() || seen.find(child) != seen.end())
            continue;
        const std::size_t before = nodes.size();
        Collect(child, id, live, seen, nodes);
        if(nodes.size() > before)
            nodes[parent_index].children.push_back(nodes[before].id);
    }
}
} // namespace

std::string TVPBuildLayerAccessibilityTreeJson(tTVPLayerManager *manager) {
    if(!manager)
        return "{\"root\":null,\"nodes\":[]}";
    tTJSNI_BaseLayer *primary = manager->GetPrimaryLayer();
    if(!primary)
        return "{\"root\":null,\"nodes\":[]}";

    std::unordered_set<tTJSNI_BaseLayer *> live;
    for(tTJSNI_BaseLayer *layer : manager->GetAllNodes())
        if(layer)
            live.insert(layer);
    std::vector<Node> nodes;
    std::unordered_set<tTJSNI_BaseLayer *> seen;
    Collect(primary, {}, live, seen, nodes);
    if(nodes.empty())
        return "{\"root\":null,\"nodes\":[]}";

    std::string out = "{\"root\":";
    AppendJsonString(out, nodes.front().id);
    out += ",\"nodes\":[";
    for(std::size_t i = 0; i < nodes.size(); ++i) {
        if(i)
            out.push_back(',');
        const Node &node = nodes[i];
        tTJSNI_BaseLayer *layer = node.layer;
        const bool action = layer->GetActionOwnerNoAddRef().Object != nullptr;
        const char *role = i == 0 ? "window" : action ? "button" :
            layer->GetHasImage() ? "image" : "container";
        out += "{\"id\":";
        AppendJsonString(out, node.id);
        out += ",\"parent\":";
        if(node.parent.empty()) out += "null";
        else AppendJsonString(out, node.parent);
        out += ",\"children\":[";
        for(std::size_t j = 0; j < node.children.size(); ++j) {
            if(j) out.push_back(',');
            AppendJsonString(out, node.children[j]);
        }
        out += "],\"role\":";
        AppendJsonString(out, role);
        const std::string name = layer->GetName().AsStdString();
        out += ",\"label\":";
        AppendJsonString(out, name);
        out += ",\"name\":";
        AppendJsonString(out, name);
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
