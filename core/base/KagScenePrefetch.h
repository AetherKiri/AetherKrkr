#pragma once

#include "tjsCommHead.h"

// Read literal redraws from KAGEX's compiled, linear scenario data without
// invoking getLine or expanding tags. Start while the previous transition
// plays, with the page break as a fallback. Never follow control flow.
inline const tjs_char *TVPGetKagScenePrefetchScript() {
    return TJS_W(R"tjs(
(function() {
    if (typeof global.KAGWorldPlugin != "Object") return;
    var world = global.KAGWorldPlugin;
    if (typeof world.addTag != "Object" || typeof world.__akAddTag != "undefined") return;
    if (typeof world.sceneplay == "Object") {
        world.__akScenePlay = &world.sceneplay;
        world.sceneplay = function() {
            if (typeof global.Motion == "Object" &&
                typeof global.Motion.scenePending == "Object" &&
                global.Motion.scenePending() && typeof this.kag.waitTime == "Object") {
                // The conductor's retry result requeues this same tag. Keep
                // drawing the old page while a fast reader catches up to I/O.
                this.kag.waitTime(1, false, true);
                return -3;
            }
            return (global.KAGWorldPlugin.__akScenePlay incontextof this)(...);
        };
    }
    world.__akAddTag = &world.addTag;
    world.addTag = function(tag) {
        var result = (global.KAGWorldPlugin.__akAddTag incontextof this)(...);
        var early = tag == "envupdate";
        if (!early && tag != "p") return result;
        try {
            if (typeof global.Motion != "Object" ||
                typeof global.Motion.prefetchScene != "Object") return result;
            var files = [], target = -1;
            var player = this.player;
            if (player && player.working && !global.kag.skipMode && this.enableMotionAnimEffect) {
                var lines = player.scenario.lines;
                if (early) {
                    if (player.cur < 1) return result;
                    var previous = lines[player.cur - 1];
                    if (!(previous instanceof "Array") || previous[0] != "envupdate" ||
                        previous[1] != "update") return result;
                    var transition = false;
                    for (var n = 3; n < previous.count; n += 2)
                        if (previous[n] == "trans") { transition = true; break; }
                    if (!transition) return result;
                }
                var messages = 0;
                for (var i = player.cur; i < lines.count && i < player.cur + 16; ++i) {
                    var line = lines[i];
                    if (early && typeof line == "String" && line.indexOf("cg_") == 0) continue;
                    if (early && typeof line == "Integer" && ++messages == 1) continue;
                    if (!(line instanceof "Array")) break;
                    if (line[0] == "startline" ||
                        (early && line[0] == "delayrun" && line[2] == "envupdate") ||
                        ((early || i == player.cur) && typeof line[0] == "Integer")) continue;
                    if (line[0] != "envupdate" || line[1] != "update") break;
                    target = i;
                    var update = line[2], motions = 0;
                    for (var j = 0; j < update.count && j < 64; ++j) {
                        var item = update[j];
                        if (!(item instanceof "Dictionary") || !item.redraw) continue;
                        var image = item.redraw.imageFile;
                        if (!(image instanceof "Dictionary") || typeof image.file != "String") continue;
                        var file = image.file;
                        if (file.indexOf(":") >= 0 || file.indexOf(">") >= 0) continue;
                        if (file.length > 4 && file.toLowerCase().substr(file.length - 4) == ".psb") {
                            if (!image.options || (!image.options.timelines && !image.options.variables)) continue;
                            if (motions >= 2) continue;
                            if (typeof global.uselzfs != "undefined") file = "lzfs://./" + file;
                            if (files.find(file) >= 0) continue;
                            ++motions;
                        } else if (files.count - motions >= 8) continue;
                        if (files.find(file) < 0) files.add(file);
                    }
                    if (!motions) files.clear();
                    break;
                }
            }
            if (early && !files.count) return result;
            var ready = void;
            if (files.count) {
                ready = function() {
                    var p = this.source, k = global.kag;
                    if (!p.working || k.skipMode || p.cur < this.cursor ||
                        p.cur > this.target || p.scenario !== this.scene) return -1;
                    if (p.cur == this.target) return 2;
                    return 1;
                } incontextof %[source:player, cursor:player.cur, scene:player.scenario, target:target];
            }
            global.Motion.prefetchScene(files, ready, target);
        } catch(e) {}
        return result;
    };
})();
)tjs");
}
