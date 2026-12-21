//---------------------------------------------------------------------------
/*
        TJS2 Script Engine
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Debugger symbol tables.
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include <cassert>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "tjsDebug.h"
#include "tjsInterCodeGen.h"

namespace TJS {

    namespace {
        std::mutex gDebuggerSymbolsMutex;

        class NameIndexCollection {
            std::map<std::u16string, int> NameWithID;
            std::vector<const std::u16string *> Names;

        public:
            int GetID(const std::u16string &name) {
                const auto it = NameWithID.find(name);
                if(it != NameWithID.end())
                    return it->second;
                const int index = static_cast<int>(Names.size());
                const auto ret = NameWithID.emplace(name, index);
                assert(ret.second);
                Names.push_back(&ret.first->first);
                return index;
            }

            const std::u16string *GetName(int id) const {
                if(id >= 0 && static_cast<size_t>(id) < Names.size())
                    return Names[static_cast<size_t>(id)];
                return nullptr;
            }
        };

        struct VariableKey {
            int VarIndex = -1;
            int RegAddr = -1;

            VariableKey() = default;
            VariableKey(int var, int reg) : VarIndex(var), RegAddr(reg) {}
        };

        NameIndexCollection gNameIndexCollection;

        int GetIDFromNameLocked(const tjs_char *name) {
            return gNameIndexCollection.GetID(
                name ? std::u16string(name) : std::u16string());
        }

        const std::u16string *GetNameFromIDLocked(int id) {
            return gNameIndexCollection.GetName(id);
        }

        void BuildScopeKeyLocked(ScopeKey &scope, const tjs_char *classname,
                                 const tjs_char *funcname,
                                 const tjs_char *filename, int codeoffset) {
            const int classindex =
                (classname && classname[0]) ? GetIDFromNameLocked(classname)
                                            : -1;
            const int funcindex =
                (funcname && funcname[0]) ? GetIDFromNameLocked(funcname) : -1;
            const int fileindex =
                (filename && filename[0]) ? GetIDFromNameLocked(filename) : -1;
            scope.Set(classindex, funcindex, fileindex, codeoffset);
        }

        class LocalVariableCollection {
            std::map<ScopeKey, std::vector<VariableKey>> Variables;

        public:
            void SetVar(const ScopeKey &scope, const tjs_char *varname,
                        int regaddr) {
                const int varindex =
                    (varname && varname[0]) ? GetIDFromNameLocked(varname) : -1;
                auto &list = Variables[scope];
                for(auto &entry : list) {
                    if(entry.VarIndex == varindex) {
                        entry.RegAddr = regaddr;
                        return;
                    }
                }
                list.emplace_back(varindex, regaddr);
            }

            void ClearVar(const ScopeKey &scope) {
                const auto it = Variables.find(scope);
                if(it != Variables.end())
                    it->second.clear();
            }

            void GetVarsRaw(const ScopeKey &scope, tTJSVariant *ra,
                            std::vector<TJSDebuggerVar> &out) const {
                out.clear();
                if(!ra)
                    return;
                const auto it = Variables.find(scope);
                if(it == Variables.end())
                    return;
                out.reserve(it->second.size());
                for(const auto &entry : it->second) {
                    const auto *name = GetNameFromIDLocked(entry.VarIndex);
                    TJSDebuggerVar var;
                    var.name = name ? *name : std::u16string(u"(unknown)");
                    var.value = TJS_GET_VM_REG(ra, entry.RegAddr);
                    out.push_back(std::move(var));
                }
            }
        };

        class ClassVariableCollection {
            std::map<int, std::vector<VariableKey>> Variables;

        public:
            void SetVar(const tjs_char *classname, const tjs_char *varname,
                        int regaddr) {
                const int classindex =
                    (classname && classname[0]) ? GetIDFromNameLocked(classname)
                                                : -1;
                const int varindex =
                    (varname && varname[0]) ? GetIDFromNameLocked(varname) : -1;
                auto &list = Variables[classindex];
                for(auto &entry : list) {
                    if(entry.VarIndex == varindex) {
                        entry.RegAddr = regaddr;
                        return;
                    }
                }
                list.emplace_back(varindex, regaddr);
            }

            void CollectMemberNames(const tjs_char *classname,
                                    tTJSVariant *da,
                                    std::vector<std::u16string> &names) const {
                names.clear();
                const int classindex =
                    (classname && classname[0]) ? GetIDFromNameLocked(classname)
                                                : -1;
                const auto it = Variables.find(classindex);
                if(it == Variables.end())
                    return;
                names.reserve(it->second.size());
                for(const auto &entry : it->second) {
                    const auto *known = GetNameFromIDLocked(entry.VarIndex);
                    if(known && !known->empty()) {
                        names.push_back(*known);
                        continue;
                    }
                    if(da) {
                        const tTJSVariant &nameVar =
                            TJS_GET_VM_REG(da, entry.RegAddr);
                        if(nameVar.Type() == tvtString) {
                            names.emplace_back(nameVar.GetString());
                        }
                    }
                }
            }
        };

        LocalVariableCollection gLocalVariables;
        ClassVariableCollection gClassVariables;
    } // namespace

    void TJSDebuggerGetScopeKey(ScopeKey &scope, const tjs_char *classname,
                                const tjs_char *funcname,
                                const tjs_char *filename, int codeoffset) {
        std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
        BuildScopeKeyLocked(scope, classname, funcname, filename, codeoffset);
    }

    void TJSDebuggerAddLocalVariable(const tjs_char *classname,
                                     const tjs_char *funcname,
                                     const tjs_char *filename, int codeoffset,
                                     const tjs_char *varname, int regaddr) {
        std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
        ScopeKey scope;
        BuildScopeKeyLocked(scope, classname, funcname, filename, codeoffset);
        gLocalVariables.SetVar(scope, varname, regaddr);
    }

    void TJSDebuggerClearLocalVariable(const tjs_char *classname,
                                       const tjs_char *funcname,
                                       const tjs_char *filename,
                                       int codeoffset) {
        std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
        ScopeKey scope;
        BuildScopeKeyLocked(scope, classname, funcname, filename, codeoffset);
        gLocalVariables.ClearVar(scope);
    }

    void TJSDebuggerAddClassVariable(const tjs_char *classname,
                                     const tjs_char *varname, int regaddr) {
        std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
        gClassVariables.SetVar(classname, varname, regaddr);
    }

    void TJSDebuggerGetLocalVariables(const ScopeKey &key, tTJSVariant *ra,
                                      std::vector<TJSDebuggerVar> &out) {
        std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
        gLocalVariables.GetVarsRaw(key, ra, out);
    }

    void TJSDebuggerGetClassVariables(const tjs_char *classname,
                                      tTJSVariant *ra, tTJSVariant *da,
                                      std::vector<TJSDebuggerVar> &out) {
        out.clear();
        if(!ra || !da)
            return;
        tTJSVariant &thisVar = TJS_GET_VM_REG(ra, TJS_TO_VM_REG_ADDR(-1));
        if(thisVar.Type() != tvtObject)
            return;
        iTJSDispatch2 *thisObj = thisVar.AsObjectNoAddRef();
        if(!thisObj)
            return;

        std::vector<std::u16string> memberNames;
        {
            std::lock_guard<std::mutex> lock(gDebuggerSymbolsMutex);
            gClassVariables.CollectMemberNames(classname, da, memberNames);
        }

        out.reserve(memberNames.size());
        for(const auto &memberName : memberNames) {
            if(memberName.empty())
                continue;
            try {
                tTJSVariant value;
                if(TJS_SUCCEEDED(thisObj->PropGet(TJS_IGNOREPROP,
                                                  memberName.c_str(), nullptr,
                                                  &value, thisObj))) {
                    out.push_back({ memberName, std::move(value) });
                }
            } catch(...) {
                // Skip properties that throw during inspection.
            }
        }
    }

} // namespace TJS
