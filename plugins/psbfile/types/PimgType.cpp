#include <algorithm>
#include <cctype>
#include <unordered_map>

#include "../PSBFile.h"
#include "PimgType.h"

namespace PSB {

#define LOGGER spdlog::get("plugin")

    bool PimgType::isThisType(const PSBFile &psb) {
        const auto objects = psb.getObjects();
        if(psb.getObjects() == nullptr) {
            return false;
        }

        if(objects->find("layers") != objects->end() &&
           objects->find("height") != objects->end() &&
           objects->find("width") != objects->end()) {
            return true;
        }

        for(const auto &[k, v] : *objects) {
            if(k.find('.') != std::string::npos &&
               dynamic_cast<PSBResource *>(v.get())) {
                return true;
            }
        }

        return false;
    }


    static void findPimgResources(
        const std::vector<std::unique_ptr<IResourceMetadata>> &list,
        IPSBValue *obj, bool deDuplication = true) {
        if(auto c = dynamic_cast<PSBList *>(obj)) {
            // Numeric layer ids match the basename through its first dot.
            // Preserve the original first-match order for duplicate ids.
            std::unordered_map<std::string, ImageMetadata *> byId;
            byId.reserve(list.size());
            for(const auto &item : list) {
                auto name = item->getName();
                name.erase(0, name.find_last_of("/\\") + 1);
                byId.emplace(name.substr(0, name.find('.')),
                             dynamic_cast<ImageMetadata *>(item.get()));
            }
            for(const auto &o : *c) {
                auto dic = dynamic_cast<PSBDictionary *>(o.get());
                if(!dic)
                    continue;
                if(dic->find("layer_id") != dic->end()) {
                    int layerId = 0;
                    if(auto sLayerId = dynamic_cast<PSBString *>(
                           (*dic)["layer_id"].get())) {
                        layerId = std::stoi(sLayerId->value);
                    } else if(auto nLayerId = dynamic_cast<PSBNumber *>(
                                  (*dic)["layer_id"].get())) {
                        layerId = static_cast<int>(*nLayerId);
                    } else {
                        LOGGER->critical("layer_id is wrong.");
                        continue;
                    }

                    auto it = byId.find(std::to_string(layerId));
                    if(it == byId.end() || !it->second)
                        continue;
                    auto *res = it->second;

                    res->setIndex(static_cast<unsigned int>(layerId));

                    auto getIntValue = [deDuplication](const PSBNumber &num,
                                                       int ori) {
                        return deDuplication
                            ? std::max(static_cast<int>(num), ori)
                            : static_cast<int>(num);
                    };

                    if(auto nw =
                           dynamic_cast<PSBNumber *>((*dic)["width"].get())) {
                        res->setWidth(getIntValue(*nw, res->getWidth()));
                    }

                    if(auto nh =
                           dynamic_cast<PSBNumber *>((*dic)["height"].get())) {
                        res->setHeight(getIntValue(*nh, res->getHeight()));
                    }

                    if(auto nt =
                           dynamic_cast<PSBNumber *>((*dic)["top"].get())) {
                        res->setTop(getIntValue(*nt, res->getTop()));
                    }

                    if(auto nl =
                           dynamic_cast<PSBNumber *>((*dic)["left"].get())) {
                        res->setLeft(getIntValue(*nl, res->getLeft()));
                    }

                    if(auto no =
                           dynamic_cast<PSBNumber *>((*dic)["opacity"].get())) {
                        res->setOpacity(getIntValue(*no, res->getOpacity()));
                    }

                    if(auto gLayerId = dynamic_cast<PSBNumber *>(
                           (*dic)["group_layer_id"].get())) {
                        res->setPart(
                            fmt::format("{}", static_cast<int>(*gLayerId)));
                    }

                    if(auto nv =
                           dynamic_cast<PSBNumber *>((*dic)["visible"].get())) {
                        res->setVisible(static_cast<int>(*nv) != 0);
                    }

                    if(auto nn =
                           dynamic_cast<PSBString *>((*dic)["name"].get())) {
                        res->setLabel(nn->value);
                    }
                    if(auto lt = dynamic_cast<PSBNumber *>(
                           (*dic)["layer_type"].get())) {
                        res->setLayerType(static_cast<int>(*lt));
                    }
                }
            }
        }
    }

    bool endsWithCI(const std::string &str, const std::string &suffix) {
        if(suffix.size() > str.size())
            return false;
        return std::equal(
            suffix.rbegin(), suffix.rend(), str.rbegin(),
            [](char a, char b) { return std::tolower(a) == std::tolower(b); });
    }

    std::vector<std::unique_ptr<IResourceMetadata>>
    PimgType::collectResources(const PSBFile &psb, bool deDuplication) {
        std::vector<std::unique_ptr<IResourceMetadata>> resourceList;
        resourceList.reserve(psb.resources.size());
        auto objs = psb.getObjects();
        if(!objs)
            return resourceList;
        for(const auto &[k, v] : *objs) {

            if(const auto resource =
                   std::dynamic_pointer_cast<const PSBResource>(v)) {

                auto meta = std::make_unique<ImageMetadata>();
                meta->setName(k);
                meta->setResource(std::make_shared<PSBResource>(*resource));
                meta->setCompress(endsWithCI(k, ".tlg")
                                      ? PSBCompressType::Tlg
                                      : PSBCompressType::ByName);
                meta->setPSBType(PSBType::Pimg);
                meta->setSpec(psb.getPlatform());

                resourceList.push_back(std::move(meta));
            }
        }
        findPimgResources(resourceList, (*objs)[G_PimgSourceKey].get(),
                          deDuplication);

        return resourceList;
    }
} // namespace PSB
