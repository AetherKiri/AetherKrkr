#pragma once

#include "tjsCommHead.h"

// KAGEX queues a page break after advancing the compiled scenario cursor.
// Read only literal redraws in the next linear update. Do not call getLine,
// expand tags or cross a choice, jump or another message while looking ahead.
inline const tjs_char *TVPGetKagScenePrefetchScript() {
    return TJS_W(R"tjs(
(function() {
    if (typeof global.KAGWorldPlugin != "Object") return;
    var world = global.KAGWorldPlugin;
    if (typeof world.addTag != "Object" || typeof world.__akAddTag != "undefined") return;
    world.__akAddTag = &world.addTag;
    world.addTag = function(tag) {
        var result = (global.KAGWorldPlugin.__akAddTag incontextof this)(...);
        if (tag != "p") return result;
        try {
            if (typeof global.Motion != "Object" ||
                typeof global.Motion.prefetchScene != "Object") return result;
            var files = [];
            var player = this.player;
            if (player && player.working && !global.kag.skipMode && this.enableMotionAnimEffect) {
                var lines = player.scenario.lines;
                for (var i = player.cur; i < lines.count && i < player.cur + 8; ++i) {
                    var line = lines[i];
                    if (!(line instanceof "Array")) break;
                    if (line[0] == "startline" ||
                        (i == player.cur && typeof line[0] == "Integer")) continue;
                    if (line[0] != "envupdate" || line[1] != "update") break;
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
            // The page tag is queued before text reveal. Only run VM/SDK
            // work once the page is actually waiting for a fresh click.
            var ready = void;
            if (files.count) {
                ready = function() {
                    var p = this.source, k = global.kag;
                    if (!p.working || k.skipMode || p.cur != this.cursor ||
                        p.scenario !== this.scene) return -1;
                    var c = k.conductor, wait = c.waitUntil;
                    return !k.inTransition && c.status == c.mWait && c.lastTagName == "p" &&
                        wait.click !== void && wait.waitall === void && wait.timeout === void;
                } incontextof %[source:player, cursor:player.cur, scene:player.scenario];
            }
            global.Motion.prefetchScene(files, ready);
        } catch(e) {}
        return result;
    };
})();
)tjs");
}
