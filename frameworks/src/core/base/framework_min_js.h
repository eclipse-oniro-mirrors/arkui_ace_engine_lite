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
    "!function(t,e){'object'==typeof exports&&'undefined'!=typeof module?module.exports=e():'fu"
    "nction'==typeof define&&define.amd?define(e):(t=t||self).ViewModel=e()}(this,(function(){"
    "'use strict';var t={stack:[],push:function(t){this.stack.push(t)},pop:function(){return t"
    "his.stack.pop()},top:function(){return this.stack[this.stack.length-1]}},e=function(t){re"
    "turn'object'==typeof t&&null!==t},n=function(t,e,n){Object.defineProperty(t,e,{enumerable"
    ":!1,value:n})};function i(t,e,n,i){this._ctx=t,this._getter=e,this._fn=n,this._meta=i,thi"
    "s._lastValue=this._get()}i.prototype._get=function(){try{return t.push(this),this._getter"
    ".call(this._ctx)}finally{t.pop()}},i.prototype.update=function(){this.unsubscribe();var t"
    "=this._lastValue,n=this._get(),i=this._ctx,o=this._meta;(n!==t||e(n))&&(this._fn.call(i,n"
    ",t,o),this._lastValue=n)},i.prototype.subscribe=function(t,e){var n=t.attach(e,this);'fun"
    "ction'==typeof n&&(this._detaches||(this._detaches=new Set),this._detaches.add(n))},i.pro"
    "totype.unsubscribe=function(){var t=this._detaches;t&&(t.forEach((function(t){t()})),this"
    "._detaches.clear())};var o=[],r=0;function s(t){o[r++]=t}function a(e){this._hijacking=!0"
    ",n(e,'__ob__',this),Array.isArray(e)&&function(t){f.forEach((function(e){var i=t[e];n(t,e"
    ",(function(){var n,o=Array.prototype.slice.call(arguments);i.apply(this,o),c.PUSH===e||c."
    "UNSHIFT===e?n=o:c.SPLICE===e&&(n=o.slice(2)),n&&n.length&&n.forEach(a.of);var r=t.__ob__;"
    "r&&r.notifyParent()}))}))}(e),Object.keys(e).forEach((function(n){return function(e,n,i){"
    "var o=e.__ob__;Object.defineProperty(e,n,{enumerable:!0,get:function(){var e=t.top();e&&e"
    ".subscribe(o,n);var r=a.of(i);return a.is(r)&&r.setParent(o,n),i},set:function(t){i=t,o.n"
    "otify(n)}})}(e,n,e[n])}))}a.of=function(t){return t&&e(t)?t.__ob__?t.__ob__:new a(t):t},a"
    ".is=function(t){return t&&t._hijacking},a.prototype.attach=function(t,e){if(void 0!==t&&e"
    "){this._obsMap||(this._obsMap={}),this._obsMap[t]||(this._obsMap[t]=new Set);var n=this._"
    "obsMap[t];return n.has(e)?void 0:(n.add(e),function(){n.delete(e)})}},a.prototype.notify="
    "function(t){if(void 0!==t&&this._obsMap&&this._obsMap[t]){var e=r;this._obsMap[t].forEach"
    "(s);var n=this._obsMap[t];try{for(var i=e;i<r;i++){var a=o[i];n.has(a)&&a.update()}}final"
    "ly{for(var c=e;c<r;c++)o[c]=null;r=e}}},a.prototype.setParent=function(t,e){this._parent="
    "t,this._key=e},a.prototype.notifyParent=function(){this._parent&&this._parent.notify(this"
    "._key)};var c={PUSH:'push',POP:'pop',UNSHIFT:'unshift',SHIFT:'shift',SORT:'sort',SPLICE:'"
    "splice',REVERSE:'reverse'},f=Object.keys(c).map((function(t){return c[t]}));function u(t)"
    "{if(!(this instanceof u))return new u(t);var e=this._vm=this;'[object Object]'===Object.p"
    "rototype.toString.call(t)&&Object.keys(t).forEach((function(n){var i=t[n];'render'===n?e."
    "$render=i:'data'===n?function(t,e){'function'==typeof e&&(e=e.call(t,t));if('undefined'!="
    "typeof __appVing__&&__appVing__)return void(t.data=e);Object.keys(e).forEach((function(n)"
    "{return function(t,e,n){Object.defineProperty(t,n,{enumerable:!1,configurable:!0,get:func"
    "tion(){return e[n]},set:function(t){e[n]=t}})}(t,e,n)})),a.of(e)}(e,i):'styleSheet'===n?i"
    "nitStyleSheet(i):'function'==typeof i&&(e[n]=i.bind(e))}))}return u.prototype.$watch=func"
    "tion(t,e,n){return new i(this,t,e,n)},u}));";
#endif
#endif // OHOS_ACELITE_FRAMEWORK_MIN_JS_H