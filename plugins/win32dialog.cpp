
#include "ncbind.hpp"
#include "ConfigManager/LocaleConfigManager.h"
#include "Platform.h"
#include "tjsInterCodeGen.h"
#include "tjsNative.h"

#include <vector>

#define NCB_MODULE_NAME TJS_W("win32dialog.dll")

namespace {

bool IsPropertyObject(iTJSDispatch2 *object) {
    if(!object)
        return false;
    if(object->IsInstanceOf(0, nullptr, nullptr, TJS_W("Property"), object) ==
       TJS_S_TRUE)
        return true;
    if(auto *ctx = dynamic_cast<tTJSInterCodeContext *>(object)) {
        const auto type = ctx->GetContextType();
        return type == ctProperty || type == ctPropertyGetter ||
               type == ctPropertySetter;
    }
    return dynamic_cast<tTJSNativeClassProperty *>(object) != nullptr;
}

tjs_error WIN32DialogInputBox(tTJSVariant *result, tjs_int numparams,
                              tTJSVariant **param, iTJSDispatch2 *) {
    if(numparams < 3)
        return TJS_E_BADPARAMCOUNT;
    ttstr value = *param[2];
    ttstr caption = *param[0], prompt = *param[1];
    std::vector<ttstr> btns;
    btns.emplace_back(LocaleConfigManager::GetInstance()->GetText("msgbox_ok"));
    btns.emplace_back(LocaleConfigManager::GetInstance()->GetText("cancel"));
    const int ret = TVPShowSimpleInputBox(value, caption, prompt, btns);
    if(result) {
        if(ret == 0)
            *result = value;
        else
            result->Clear();
    }
    return TJS_S_OK;
}

void AttachWIN32DialogInputBox() {
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    if(!global)
        return;
    tTJSVariant dialogVar, systemVar;
    const tjs_error dialogStatus = global->PropGet(
        TJS_IGNOREPROP, TJS_W("WIN32Dialog"), nullptr, &dialogVar, global);
    const tjs_error systemStatus = global->PropGet(
        TJS_IGNOREPROP, TJS_W("System"), nullptr, &systemVar, global);
    global->Release();
    if(TJS_FAILED(dialogStatus) || dialogVar.Type() != tvtObject ||
       !dialogVar.AsObjectNoAddRef() || TJS_FAILED(systemStatus) ||
       systemVar.Type() != tvtObject || !systemVar.AsObjectNoAddRef())
        return;

    iTJSDispatch2 *dialog = dialogVar.AsObjectNoAddRef();
    iTJSDispatch2 *system = systemVar.AsObjectNoAddRef();
    tTJSVariant inputVar;
    // Read with TJS_IGNOREPROP so a pre-installed lazy K2Compat property on
    // System.inputString is never executed while loading win32dialog.dll.
    if(TJS_FAILED(system->PropGet(TJS_IGNOREPROP, TJS_W("inputString"),
                                  nullptr, &inputVar, system)) ||
       inputVar.Type() != tvtObject || !inputVar.AsObjectNoAddRef())
        return;

    if(IsPropertyObject(inputVar.AsObjectNoAddRef())) {
        iTJSDispatch2 *fallback = TJSCreateNativeClassMethod(&WIN32DialogInputBox);
        if(!fallback)
            return;
        tTJSVariant fallbackVar(fallback);
        fallback->Release();
        dialog->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, TJS_W("inputBox"),
                        nullptr, &fallbackVar, dialog);
        return;
    }

    dialog->PropSet(TJS_MEMBERENSURE | TJS_IGNOREPROP, TJS_W("inputBox"),
                    nullptr, &inputVar, dialog);
}

} // namespace

static void InitPlugin_WIN32Dialog() {
    TVPExecuteScript(TJS_W(
        // K2Compat may replace System.inputString before or after loading this
        // module; inputBox is attached without invoking property getters below.
        R"tjs(
class WIN32DialogHeader {
    var title = "", cx = 0, cy = 0, dlgItems = 0;
    function store(data) {
        title = data.title; cx = data.cx; cy = data.cy; dlgItems = data.dlgItems;
    }
}
class WIN32DialogItem {
    var id, windowClass, title, style;
    function store(data) {
        id = data.id; windowClass = data.windowClass; title = data.title; style = data.style;
    }
}
class WIN32Dialog {
    var modeless = false, width, height, caption, _controls, _status;
    function WIN32Dialog(owner) { _controls = []; }
    function finalize() { _controls = void; }

    // Template objects can be invalidated immediately after makeTemplate.
    function makeTemplate(head, *) {
        var parts = [];
        parts.push(*);
        caption = head.title; width = head.cx; height = head.cy;
        _controls.clear();
        for(var i = 0; i < parts.count; ++i) {
            var part = parts[i];
            _controls.add(%[id:part.id, kind:part.windowClass, text:(string)part.title,
                            enabled:!(part.style & 0x08000000), checked:0]);
        }
    }
    function getItem(id) {
        for(var i = 0; i < _controls.count; ++i)
            if(_controls[i].id == id) return _controls[i];
    }
    function getItemEnabled(id) { var c = getItem(id); return c !== void && c.enabled; }
    function setItemEnabled(id, enabled) {
        var c = getItem(id);
        if(c === void) return false;
        c.enabled = enabled;
        return true;
    }
    function getItemText(id) { var c = getItem(id); return c === void ? "" : c.text; }
    function setItemText(id, value) {
        var c = getItem(id);
        if(c === void) return false;
        c.text = (string)value;
        return true;
    }
    function setItemInt(id, value) { return setItemText(id, (int)value); }
    function getItemInt(id) { return (int)getItemText(id); }
    function sendItemMessage(id, msg, wp = 0, lp = 0) {
        var c = getItem(id);
        if(c === void) return 0;
        if(msg == 0x00f1) c.checked = wp;
        if(msg == 0x00f0 || msg == 0x00f2) return c.checked;
        return 0;
    }
    function onInit(msg, wp, lp) { return false; }
    function onCommand(msg, wp, lp) { return false; }
    function close(code = 2) { _status = code; return true; }
    function open(win) {
        _status = void;
        this.onInit(0x110, 0, 0);
        if(_status !== void) return _status;
        var prompt = "", edit, supported = !modeless, buttons = [], codes = [];
        for(var i = 0; i < _controls.count; ++i) {
            var c = _controls[i];
            if(c.kind == 0x82 || c.kind == "static")
                prompt += (prompt == "" ? "" : "\n") + c.text;
            else if((c.kind == 0x81 || c.kind == "edit") && edit === void) edit = c;
            else if(c.kind == 0x80 || c.kind == "button") {
                if(c.enabled) { buttons.add(c.text); codes.add(c.id); }
            } else supported = false;
        }
        var code = 2;
        if(supported && edit === void && buttons.count > 0) {
            var choice = global.System.inform(prompt, caption, buttons);
            if(choice >= 0 && choice < codes.count) code = codes[choice];
        } else if(supported && edit !== void && edit.enabled &&
                  typeof global.WIN32Dialog.inputBox == "Object") {
            var value = (global.WIN32Dialog.inputBox incontextof global.System)(caption, prompt, edit.text);
            if(value !== void) { edit.text = (string)value; code = 1; }
        }
        this.onCommand(0x111, code, 0);
        if(_status === void) this.close(code);
        return _status;
    }
    function messageBox(a, b, c, d) {
        var message = d === void ? a : b;
        var title = d === void ? b : c;
        var mode = (int)(d === void ? c : d) & 15;
        var labels, codes;
        switch(mode) {
        case 1: labels = ["OK","Cancel"]; codes = [1,2]; break;
        case 2: labels = ["Abort","Retry","Ignore"]; codes = [3,4,5]; break;
        case 3: labels = ["Yes","No","Cancel"]; codes = [6,7,2]; break;
        case 4: labels = ["Yes","No"]; codes = [6,7]; break;
        case 5: labels = ["Retry","Cancel"]; codes = [4,2]; break;
        case 6: labels = ["Cancel","Try Again","Continue"]; codes = [2,10,11]; break;
        default: labels = ["OK"]; codes = [1];
        }
        var choice = global.System.inform((string)message, title, labels);
        return choice >= 0 && choice < codes.count ? codes[choice] : 2;
    }
}
WIN32Dialog.Header = WIN32DialogHeader;
WIN32Dialog.Items = WIN32DialogItem;
WIN32Dialog.supportsModeless = false;
WIN32Dialog.BUTTON = 0x80;
WIN32Dialog.EDIT = 0x81;
WIN32Dialog.STATIC = 0x82;
WIN32Dialog.LISTBOX = 0x83;
WIN32Dialog.SCROLLBAR = 0x84;
WIN32Dialog.COMBOBOX = 0x85;
WIN32Dialog.TRACKBAR = "msctls_trackbar32";
WIN32Dialog.LISTVIEW = "SysListView32";
WIN32Dialog.DS_CENTER = 0x800;
WIN32Dialog.WS_BORDER = 0x800000;
WIN32Dialog.WS_TABSTOP = 0x10000;
WIN32Dialog.WS_GROUP = 0x20000;
WIN32Dialog.WS_VSCROLL = 0x200000;
WIN32Dialog.WS_VISIBLE = 0x10000000;
WIN32Dialog.WS_CHILD = 0x40000000;
WIN32Dialog.WS_DISABLED = 0x08000000;
WIN32Dialog.ES_LEFT = 0;
WIN32Dialog.ES_AUTOHSCROLL = 0x80;
WIN32Dialog.LBS_NOTIFY = 1;
WIN32Dialog.CBS_DROPDOWN = 2;
WIN32Dialog.CBS_AUTOHSCROLL = 0x40;
WIN32Dialog.LVS_REPORT = 1;
WIN32Dialog.TBS_HORZ = 0;
WIN32Dialog.TBS_AUTOTICKS = 1;
WIN32Dialog.SS_LEFT = 0;
WIN32Dialog.BS_PUSHBUTTON = 0;
WIN32Dialog.BS_DEFPUSHBUTTON = 1;
WIN32Dialog.BS_CHECKBOX = 2;
WIN32Dialog.BS_AUTOCHECKBOX = 3;
WIN32Dialog.BS_RADIOBUTTON = 4;
WIN32Dialog.BS_AUTORADIOBUTTON = 9;
WIN32Dialog.BM_GETCHECK = 0xf0;
WIN32Dialog.BM_SETCHECK = 0xf1;
WIN32Dialog.BM_GETSTATE = 0xf2;
WIN32Dialog.initCommonControlsEx = function(classes) { return true; };
WIN32Dialog.MB_OK = 0;
WIN32Dialog.MB_OKCANCEL = 1;
WIN32Dialog.MB_ABORTRETRYIGNORE = 2;
WIN32Dialog.MB_YESNOCANCEL = 3;
WIN32Dialog.MB_YESNO = 4;
WIN32Dialog.MB_RETRYCANCEL = 5;
WIN32Dialog.MB_CANCELTRYCONTINUE = 6;
WIN32Dialog.MB_ICONHAND = 0x10;
WIN32Dialog.MB_ICONSTOP = 0x10;
WIN32Dialog.MB_ICONERROR = 0x10;
WIN32Dialog.MB_ICONQUESTION = 0x20;
WIN32Dialog.MB_ICONEXCLAMATION = 0x30;
WIN32Dialog.MB_ICONWARNING = 0x30;
WIN32Dialog.MB_ICONASTERISK = 0x40;
WIN32Dialog.MB_ICONINFORMATION = 0x40;
WIN32Dialog.MB_DEFBUTTON1 = 0;
WIN32Dialog.MB_DEFBUTTON2 = 0x100;
WIN32Dialog.MB_DEFBUTTON3 = 0x200;
WIN32Dialog.MB_DEFBUTTON4 = 0x300;
WIN32Dialog.DS_SETFONT = 0x40;
WIN32Dialog.DS_MODALFRAME = 0x80;
WIN32Dialog.WS_POPUP = 0x80000000;
WIN32Dialog.WS_CAPTION = 0x00c00000;
WIN32Dialog.WS_SYSMENU = 0x00080000;
WIN32Dialog.FW_DONTCARE = 0;
WIN32Dialog.FW_THIN = 100;
WIN32Dialog.FW_EXTRALIGHT = 200;
WIN32Dialog.FW_LIGHT = 300;
WIN32Dialog.FW_NORMAL = 400;
WIN32Dialog.FW_MEDIUM = 500;
WIN32Dialog.FW_SEMIBOLD = 600;
WIN32Dialog.FW_BOLD = 700;
WIN32Dialog.FW_EXTRABOLD = 800;
WIN32Dialog.FW_HEAVY = 900;
WIN32Dialog.ICC_BAR_CLASSES = 0x00000004;
WIN32Dialog.IDOK = 1;
WIN32Dialog.IDCANCEL = 2;
WIN32Dialog.IDABORT = 3;
WIN32Dialog.IDRETRY = 4;
WIN32Dialog.IDIGNORE = 5;
WIN32Dialog.IDYES = 6;
WIN32Dialog.IDNO = 7;
WIN32Dialog.IDTRYAGAIN = 10;
WIN32Dialog.IDCONTINUE = 11;
)tjs"));
    AttachWIN32DialogInputBox();
}

NCB_PRE_REGIST_CALLBACK(InitPlugin_WIN32Dialog);
