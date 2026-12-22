/*
 * Copyright (c) 2020-2023 Huawei Device Co., Ltd.
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef OHOS_ACELITE_FRAMEWORK_MIN_JS_H
#define OHOS_ACELITE_FRAMEWORK_MIN_JS_H

// AUTO GENERATED, PLEASE DO NOT EDIT DIRECTLY
#include <stdint.h>

#ifndef ACELITE_FRAMEWORK_RAW_BUFFER
#error THIS FILE CAN ONLY BE INCLUDED BY RAW BUFFER CPP
#endif

#ifndef OHOS_ACELITE_FRAMEWORK_MIN_JS_BUFFER
#define OHOS_ACELITE_FRAMEWORK_MIN_JS_BUFFER
const char * const g_frameworkJSBuffer =
    "!function(t,e){'object'==typeof exports&&'undefined'!=typeof module?module.exports=e():'fun"
    "ction'==typeof define&&define.amd?define(e):(t=t||self).ViewModel=e()}(this,(function(){'u"
    "se strict';var t={stack:[],push:function(t){this.stack.push(t)},pop:function(){return this"
    ".stack.pop()},top:function(){return this.stack[this.stack.length-1]}},e=function(t){return"
    "'object'==typeof t&&null!==t},n=function(t,e,n){Object.defineProperty(t,e,{enumerable:!1,v"
    "alue:n})};function i(t,e,n,i){this._ctx=t,this._getter=e,this._fn=n,this._meta=i,this._las"
    "tValue=this._get()}i.prototype._get=function(){try{return t.push(this),this._getter.call(t"
    "his._ctx)}finally{t.pop()}},i.prototype.update=function(){this.unsubscribe();var t=this._l"
    "astValue,n=this._get(),i=this._ctx,o=this._meta;(n!==t||e(n))&&(this._fn.call(i,n,t,o),thi"
    "s._lastValue=n)},i.prototype.subscribe=function(t,e){var n=t.attach(e,this);'function'==ty"
    "peof n&&(this._detaches||(this._detaches=new Set),this._detaches.add(n))},i.prototype.unsu"
    "bscribe=function(){var t=this._detaches;t&&(t.forEach((function(t){t()})),this._detaches.c"
    "lear())};var o=[],r=0;function s(e){this._hijacking=!0,n(e,'__ob__',this),Array.isArray(e)"
    "&&function(t){c.forEach((function(e){var i=t[e];n(t,e,(function(){var n,o=Array.prototype."
    "slice.call(arguments);i.apply(this,o),a.PUSH===e||a.UNSHIFT===e?n=o:a.SPLICE===e&&(n=o.sli"
    "ce(2)),n&&n.length&&n.forEach(s.of);var r=t.__ob__;r&&r.notifyParent()}))}))}(e),Object.ke"
    "ys(e).forEach((function(n){return function(e,n,i){var o=e.__ob__;Object.defineProperty(e,n"
    ",{enumerable:!0,get:function(){var e=t.top();e&&e.subscribe(o,n);var r=s.of(i);return s.is"
    "(r)&&r.setParent(o,n),i},set:function(t){i=t,o.notify(n)}})}(e,n,e[n])}))}s.of=function(t)"
    "{return t&&e(t)?t.__ob__?t.__ob__:new s(t):t},s.is=function(t){return t&&t._hijacking},s.p"
    "rototype.attach=function(t,e){if(void 0!==t&&e){this._obsMap||(this._obsMap={}),this._obsM"
    "ap[t]||(this._obsMap[t]=new Set);var n=this._obsMap[t];return n.has(e)?void 0:(n.add(e),fu"
    "nction(){n.delete(e)})}},s.prototype.notify=function(t){if(void 0!==t&&this._obsMap&&this."
    "_obsMap[t]){var e=r;this._obsMap[t].forEach((function(t){o[r++]=t}));try{for(var n=e;n<r;n"
    "++)o[n].update()}finally{for(var i=e;i<r;i++)o[i]=null;r=e}}},s.prototype.setParent=functi"
    "on(t,e){this._parent=t,this._key=e},s.prototype.notifyParent=function(){this._parent&&this"
    "._parent.notify(this._key)};var a={PUSH:'push',POP:'pop',UNSHIFT:'unshift',SHIFT:'shift',S"
    "ORT:'sort',SPLICE:'splice',REVERSE:'reverse'},c=Object.keys(a).map((function(t){return a[t"
    "]}));function f(t){if(!(this instanceof f))return new f(t);var e=this._vm=this;'[object Ob"
    "ject]'===Object.prototype.toString.call(t)&&Object.keys(t).forEach((function(n){var i=t[n]"
    ";'render'===n?e.$render=i:'data'===n?function(t,e){'function'==typeof e&&(e=e.call(t,t));i"
    "f('undefined'!=typeof __appVing__&&__appVing__)return void(t.data=e);Object.keys(e).forEac"
    "h((function(n){return function(t,e,n){Object.defineProperty(t,n,{enumerable:!1,configurabl"
    "e:!0,get:function(){return e[n]},set:function(t){e[n]=t}})}(t,e,n)})),s.of(e)}(e,i):'style"
    "Sheet'===n?initStyleSheet(i):'function'==typeof i&&(e[n]=i.bind(e))}))}return f.prototype."
    "$watch=function(t,e,n){return new i(this,t,e,n)},f}));";
#endif
#endif // OHOS_ACELITE_FRAMEWORK_MIN_JS_H