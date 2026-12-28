#include <catch2/catch_test_macros.hpp>

#include "LayerImpl.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"
#include "SysInitIntf.h"
#include "SystemControl.h"
#include "WindowIntf.h"
#include "ncbind.hpp"
#include "tvpgl.h"
#include "psdfile.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

extern tTJS *TVPScriptEngine;
extern "C" void TVPRegisterPSDPluginAnchor();

namespace {
namespace fs = std::filesystem;

struct PsdRuntime {
    fs::path dir = fs::temp_directory_path() /
        ("aether-psd-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ttstr previousDir = TVPNormalizeStorageName(TJS_W("./"));
    ttstr previousProject = TVPProjectDir;
    tTJS *previousEngine = TVPScriptEngine;

    std::unique_ptr<tTVPSystemControl> control;

    PsdRuntime() {
        TVPInitTVPGL();
        fs::create_directory(dir);
        TVPSetCurrentDirectory(ttstr(dir.string() + "/"));
        TVPProjectDir = TVPNormalizeStorageName(TJS_W("./"));
        TVPSetCommandLine(TJS_W("renderer"), TJS_W("software"));
        control = std::make_unique<tTVPSystemControl>();
        TVPSystemControl = control.get();
        TVPRegisterPSDPluginAnchor();
        TVPScriptEngine = new tTJS();
        auto *global = TVPScriptEngine->GetGlobalNoAddRef();
        for (const auto &entry : {
                std::make_pair(TJS_W("Window"), TVPCreateNativeClass_Window()),
                std::make_pair(TJS_W("Layer"), TVPCreateNativeClass_Layer())}) {
            tTJSVariant value(entry.second);
            global->PropSet(TJS_MEMBERENSURE, entry.first, nullptr, &value, global);
            entry.second->Release();
        }
        ncbAutoRegister::AllRegist();
        TVPScriptEngine->ExecScript(TJS_W(
            "var window = new Window(), primary = new Layer(window, null);"
            "var target = new Layer(window, primary);"));
    }

    ~PsdRuntime() {
        TVPScriptEngine->ExecScript(TJS_W("invalidate target; invalidate primary; invalidate window;"));
        TVPScriptEngine->Release();
        TVPSystemControl = nullptr;
        TVPSystemControlAlive = false;
        TVPScriptEngine = previousEngine;
        TVPProjectDir = previousProject;
        TVPSetCurrentDirectory(previousDir);
        TVPClearStorageCaches();
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

tjs_int evaluate(const tjs_char *expression) {
    tTJSVariant result;
    TVPScriptEngine->EvalExpression(expression, &result);
    return result.AsInteger();
}

TEST_CASE("PSD reload replaces layers and psd:// exposes a packed BMP after plugin reload",
          "[psdfile]") {
    PsdRuntime runtime;
    const auto path = runtime.dir / "sample.psd";
    constexpr std::array<uint8_t, 8> pixels{12, 34, 56, 255, 78, 90, 123, 255};
    {
        psd::PSDFile fixture;
        REQUIRE(fixture.createBlank(2, 1));
        REQUIRE(fixture.addLayer("sample", 0, 0, pixels.data(), 2, 1) == 0);
        REQUIRE(fixture.setMergedImage(pixels.data(), 2, 1));
        REQUIRE(fixture.save(path.string().c_str()));
    }
    std::ifstream input(path, std::ios::binary);
    std::vector<tjs_uint8> bytes(std::istreambuf_iterator<char>(input), {});
    REQUIRE_FALSE(bytes.empty());
    tTJSVariant data(bytes.data(), static_cast<tjs_uint>(bytes.size()));
    auto *global = TVPScriptEngine->GetGlobalNoAddRef();
    REQUIRE(TJS_SUCCEEDED(global->PropSet(TJS_MEMBERENSURE, TJS_W("psdData"),
                                          nullptr, &data, global)));

    for (int cycle = 0; cycle < 2; ++cycle) {
        CAPTURE(cycle);
        REQUIRE(ncbAutoRegister::LoadModule(TJS_W("psd.dll")));
        TVPScriptEngine->ExecScript(TJS_W("var doc = new PSD();"));
        REQUIRE(evaluate(TJS_W("doc.createBlank(8, 4)")) == 1);
        REQUIRE(evaluate(TJS_W("doc.width")) == 8);
        REQUIRE(evaluate(TJS_W("doc.loadOctet(psdData)")) == 1);
        REQUIRE(evaluate(TJS_W("doc.layer_count")) == 1);
        REQUIRE(evaluate(TJS_W("doc.load('sample.psd')")) == 1);
        REQUIRE(evaluate(TJS_W("doc.layer_count")) == 1);
        REQUIRE(evaluate(TJS_W("doc.getLayerInfo(0).width")) == 2);
        REQUIRE(evaluate(TJS_W("doc.layerAt(1, 0)")) == 0);
        TVPScriptEngine->ExecScript(TJS_W(
            "target.setSize(1,1); target.setImageSize(1,1); doc.getLayerData(target,0);"));
        REQUIRE(evaluate(TJS_W("target.width")) == 2);
        REQUIRE(evaluate(TJS_W("target.getMainPixel(0,0)")) == 0x38220c);
        TVPScriptEngine->ExecScript(TJS_W("doc.getComposite(target);"));
        REQUIRE(evaluate(TJS_W("target.getMainPixel(1,0)")) == 0x7b5a4e);
        REQUIRE(evaluate(TJS_W("doc.getBlend(target)")) == 1);
        REQUIRE(evaluate(TJS_W("target.getMainPixel(0,0)")) == 0x38220c);
        auto id = evaluate(TJS_W("doc.getLayerInfo(0).layer_id"));
        auto name = ttstr("psd://sample.psd/id/" + std::to_string(id) + ".bmp");
        {
            std::unique_ptr<tTJSBinaryStream> image(TVPCreateStream(name, TJS_BS_READ));
            REQUIRE(image);
            std::array<uint8_t, 54> header{};
            REQUIRE(image->Read(header.data(), header.size()) == header.size());
            REQUIRE(header[0] == 'B');
            REQUIRE(header[1] == 'M');
            REQUIRE(header[10] == header.size());
            std::array<uint8_t, pixels.size()> decoded{};
            REQUIRE(image->Read(decoded.data(), decoded.size()) == decoded.size());
            REQUIRE(decoded == pixels);
        }
        TVPScriptEngine->ExecScript(TJS_W("target.setMainPixel(0,0,0x113355);"));
        REQUIRE(evaluate(TJS_W("doc.setLayerPixels(0,target)")) == 1);
        TVPScriptEngine->ExecScript(TJS_W("target.setMainPixel(0,0,0); doc.getLayerData(target,0);"));
        REQUIRE(evaluate(TJS_W("target.getMainPixel(0,0)")) == 0x113355);
        TVPScriptEngine->ExecScript(TJS_W("PSD.clearStorageCache(); doc.clear(); invalidate doc; doc=void;"));
        REQUIRE(ncbAutoRegister::UnloadModule(TJS_W("psd.dll")));
    }
}
} // namespace
