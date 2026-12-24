// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#include "home_assistant_settings_server.h"

#include <cJSON.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <wifi_manager.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "home_assistant.h"
#include "media/manual_radio.h"
#include "web_files.h"
#include "weather/weather_service.h"

namespace {

constexpr char TAG[] = "HASettings";
constexpr size_t kMaxRequestBody = 2048;
constexpr size_t kMaxUrlLength = 256;
constexpr size_t kMaxTokenLength = 1024;

// One page for the whole web portal: tabs (Home Assistant, Radio, Weather) and a language switch (RU / EN).
constexpr char kPortalHtml[] = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>FNK0104</title>
<style>
:root{color-scheme:dark;font-family:system-ui,sans-serif;background:#111827;color:#f3f4f6}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;display:grid;place-items:start center;padding:1rem}
main{width:min(100%,46rem);background:#1f2937;border:1px solid #374151;border-radius:1rem;padding:1.25rem;box-shadow:0 1rem 3rem #0004}
header{display:flex;align-items:center;justify-content:space-between;gap:1rem}
h1{font-size:1.35rem;margin:0}
.lang{display:flex;gap:.3rem}
.lang button,.tabs button{border:1px solid #4b5563;background:#111827;color:#d1d5db;border-radius:.5rem;padding:.35rem .7rem;font:inherit;cursor:pointer;margin:0}
.lang button.on,.tabs button.on{background:#2563eb;border-color:#2563eb;color:#fff}
.tabs{display:flex;flex-wrap:wrap;gap:.4rem;margin:1.1rem 0 .4rem;border-bottom:1px solid #374151;padding-bottom:.7rem}
.tabs button{padding:.5rem .6rem;white-space:nowrap}
section{display:none}section.on{display:block}
p{color:#9ca3af;margin:.5rem 0 1rem;font-size:.92rem}
label{display:block;margin:.9rem 0 .35rem;font-size:.9rem;color:#d1d5db}
input{width:100%;padding:.7rem .75rem;border-radius:.55rem;border:1px solid #4b5563;background:#111827;color:#f9fafb;font:inherit}
.row{display:flex;gap:.65rem;margin-top:1.1rem;flex-wrap:wrap}
button.act{border:0;border-radius:.55rem;padding:.7rem 1rem;background:#2563eb;color:#fff;font:inherit;cursor:pointer}
button.sec{background:#4b5563}
button.del{border:0;border-radius:.5rem;background:#4b5563;color:#fff;font:inherit;cursor:pointer;padding:.4rem .7rem}
button:disabled{opacity:.55;cursor:wait}
.status{min-height:1.3rem;margin-top:.9rem;font-size:.9rem;color:#93c5fd}
ul{list-style:none;padding:0;margin:1.2rem 0 0}
li{display:flex;gap:.7rem;align-items:center;padding:.55rem 0;border-top:1px solid #374151}
li div{flex:1;min-width:0}li b{display:block;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
li span{display:block;color:#9ca3af;font-size:.8rem;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
small{display:block;color:#9ca3af;margin-top:1rem}
</style></head><body><main>
<header><h1>FNK0104</h1><div class="lang"><button id="l-ru" type="button">RU</button><button id="l-en" type="button">EN</button></div></header>
<nav class="tabs"><button id="t-ha" type="button" data-i="tab_ha"></button><button id="t-radio" type="button" data-i="tab_radio"></button><button id="t-weather" type="button" data-i="tab_weather"></button><button id="t-files" type="button" data-i="tab_files"></button><button id="t-lists" type="button" data-i="tab_lists"></button><button id="t-texts" type="button" data-i="tab_texts"></button><button id="t-notes" type="button" data-i="tab_notes"></button></nav>

<section id="p-ha">
<p data-i="ha_desc"></p>
<form id="ha-form"><label for="ha-url" data-i="ha_url"></label>
<input id="ha-url" type="text" inputmode="url" placeholder="http://192.168.1.100:8123" autocomplete="url" required>
<label for="ha-token" data-i="ha_token"></label>
<input id="ha-token" type="password" data-p="ha_token_ph" autocomplete="new-password">
<div class="row"><button id="ha-test" type="button" class="act sec" data-i="ha_test"></button><button id="ha-save" type="submit" class="act" data-i="save"></button></div>
</form><div id="ha-status" class="status" role="status"></div><small data-i="ha_note"></small>
</section>

<section id="p-radio">
<p data-i="radio_desc"></p>
<form id="radio-form"><label for="r-name" data-i="radio_name"></label><input id="r-name" maxlength="64" required>
<label for="r-url" data-i="radio_url"></label><input id="r-url" type="text" inputmode="url" placeholder="https://example.com/live/stream.mp3" maxlength="400" required>
<div class="row"><button id="r-add" type="submit" class="act" data-i="save"></button></div></form>
<div id="r-status" class="status" role="status"></div>
<ul id="r-list"></ul><small data-i="radio_note"></small>
</section>

<section id="p-weather">
<p data-i="w_desc"></p>
<form id="w-form"><label for="w-key" data-i="w_key"></label>
<input id="w-key" type="password" maxlength="128" autocomplete="off" required>
<div class="row"><button id="w-save" type="submit" class="act" data-i="save"></button><button id="w-del" type="button" class="act sec" data-i="w_del"></button></div>
</form><div id="w-status" class="status" role="status"></div><small data-i="w_note"></small>
</section>
</main>
<script>
const L={
ru:{tab_ha:'Home Assistant',tab_radio:'Радио',tab_weather:'Погода',tab_files:'Файлы',tab_lists:'Плейлисты',tab_texts:'Тексты',tab_notes:'Заметки',
w_desc:'Подойдёт бесплатный ключ тарифа «API для Умного дома»: yandex.ru/pogoda/b2b/smarthome. Новый ключ начинает работать примерно через 5 минут. После сохранения выберите «Яндекс» на плате: Настройки → Сеть → Погода.',w_key:'Ключ API Яндекс Погоды',w_del:'Удалить ключ',w_note:'Запрос к Яндексу уходит не чаще раза в час: это до 24 в сутки, а бесплатно доступно 30. Бесплатный тариф даёт прогноз только на сегодня и завтра, без влажности, давления и облачности: плата показывает лишь то, что прислал Яндекс. Если он не отвечает, вся погода временно берётся из Open-Meteo или MET Norway. Ключ не показывается и не возвращается этой страницей.',
w_yes:'Ключ задан.',w_no:'Ключ не задан.',w_sel:' Источник «Яндекс» выбран.',w_unsel:' Источник «Яндекс» на плате не выбран.',w_ok:' Последний запрос успешен.',w_403:' Яндекс отклонил ключ: он неверный, истёк или ещё не включился (HTTP 403). Новый ключ сохраните ещё раз через 5 минут.',w_429:' Исчерпан лимит запросов Яндекса (HTTP 429).',w_net:' Нет связи с сервером Яндекса.',w_bad:' Неожиданный ответ Яндекса.',w_http:' Ошибка Яндекса, HTTP ',w_saved:'Ключ сохранён.',w_gone:'Ключ удалён.',w_fail:'Не удалось сохранить ключ. Проверьте, что в нём нет пробелов и лишних символов.',
save:'Сохранить',del:'Удалить',
ha_desc:'Адрес Home Assistant и токен доступа. Токен нигде не показывается.',ha_url:'Адрес Home Assistant',ha_token:'Долгосрочный токен доступа',ha_token_ph:'Оставьте пустым, чтобы не менять токен',ha_test:'Проверить соединение',
ha_note:'Токен не показывается и не возвращается этой страницей.',ha_tok_yes:'Токен задан.',ha_tok_no:'Токен не задан.',ha_load_fail:'Не удалось загрузить настройки.',ha_ok_test:'Соединение установлено.',ha_fail_test:'Не удалось соединиться.',ha_ok_save:'Настройки сохранены.',ha_fail_save:'Не удалось сохранить настройки.',working:'Выполняется…',
radio_desc:'Название и адрес потока (MP3, AAC или HLS .m3u8). Станции хранятся на карте памяти и показываются в списке радио на вкладке «Мои».',radio_name:'Название',radio_url:'Адрес потока',radio_note:'До 100 станций. Адрес должен начинаться с http:// или https://.',
r_none:'Станций пока нет.',r_saved:'Станция сохранена.',r_gone:'Станция удалена.',r_fail:'Не получилось: ',r_sd:'Нужна карта памяти.',
e:{'The name is empty':'Название пустое','The name is too long':'Слишком длинное название','The text has control characters':'В тексте есть служебные символы','The address must start with http:// or https://':'Адрес должен начинаться с http:// или https://','The address is too long':'Слишком длинный адрес','The list is full':'Список заполнен','This address is already in the list':'Такой адрес уже есть в списке','The station is not in the list':'Станции нет в списке','Could not read the station file':'Не удалось прочитать файл станций','Could not write the station file':'Не удалось записать файл станций','The station file is damaged':'Файл станций повреждён'}},
en:{tab_ha:'Home Assistant',tab_radio:'Radio',tab_weather:'Weather',tab_files:'Files',tab_lists:'Playlists',tab_texts:'Texts',tab_notes:'Notes',
w_desc:'The free key of the smart home tariff is enough: yandex.ru/pogoda/b2b/smarthome. A new key starts working in about 5 minutes. After saving, choose Yandex on the board: Settings → Network → Weather.',w_key:'Yandex Weather API key',w_del:'Delete the key',w_note:'Yandex is asked at most once an hour: up to 24 requests a day, and 30 are free. The free tariff has the forecast for today and tomorrow only, without humidity, pressure and cloud cover: the board shows just what Yandex sent. When Yandex does not answer, all the weather comes from Open-Meteo or MET Norway for the time being. The key is never displayed or returned by this page.',
w_yes:'The key is set.',w_no:'No key is set.',w_sel:' Yandex is the chosen source.',w_unsel:' Yandex is not chosen on the board.',w_ok:' The last request succeeded.',w_403:' Yandex rejected the key: it is wrong, has expired or is not active yet (HTTP 403). Save a new key again in 5 minutes.',w_429:' The Yandex request limit is used up (HTTP 429).',w_net:' No connection to the Yandex server.',w_bad:' Unexpected answer from Yandex.',w_http:' Yandex error, HTTP ',w_saved:'Key saved.',w_gone:'Key deleted.',w_fail:'Could not save the key. Check that it has no spaces or extra characters.',
save:'Save',del:'Delete',
ha_desc:'The Home Assistant address and the access token. The token is never displayed.',ha_url:'Home Assistant URL',ha_token:'Long-Lived Access Token',ha_token_ph:'Leave blank to keep the current token',ha_test:'Test connection',
ha_note:'The token is never displayed or returned by this page.',ha_tok_yes:'Token is configured.',ha_tok_no:'No token is configured.',ha_load_fail:'Could not load settings.',ha_ok_test:'Connection successful.',ha_fail_test:'Connection failed.',ha_ok_save:'Settings saved.',ha_fail_save:'Could not save settings.',working:'Working…',
radio_desc:'A name and the address of the stream (MP3, AAC or HLS .m3u8). The stations are kept on the SD card and shown in the radio list on the Mine tab.',radio_name:'Name',radio_url:'Stream address',radio_note:'Up to 100 stations. The address must start with http:// or https://.',
r_none:'No stations yet.',r_saved:'Station saved.',r_gone:'Station deleted.',r_fail:'Failed: ',r_sd:'An SD card is needed.',e:{}}};
const $=i=>document.getElementById(i);
let lang='en',tab='ha',haTok=null,stations=[],wInfo=null;
try{lang=localStorage.getItem('lang')||''}catch(e){}
if(lang!=='ru'&&lang!=='en')lang=(navigator.language||'').toLowerCase().startsWith('ru')?'ru':'en';
const T=k=>L[lang][k];
function status(id,text,ok){const e=$(id);e.textContent=text;e.style.color=ok?'#86efac':'#93c5fd'}
function apply(){
document.documentElement.lang=lang;
document.querySelectorAll('[data-i]').forEach(e=>e.textContent=T(e.dataset.i));
document.querySelectorAll('[data-p]').forEach(e=>e.placeholder=T(e.dataset.p));
$('l-ru').className=lang==='ru'?'on':'';$('l-en').className=lang==='en'?'on':'';
if(haTok!==null)status('ha-status',haTok?T('ha_tok_yes'):T('ha_tok_no'),false);
showWeather();showList()}
function setLang(l){lang=l;try{localStorage.setItem('lang',l)}catch(e){}apply()}
function setTab(t){tab=t;for(const n of['ha','radio','weather'])$('p-'+n).className=$('t-'+n).className=t===n?'on':'';
try{history.replaceState(null,'','#'+t)}catch(e){}if(t==='radio')loadRadio();if(t==='weather')loadWeather()}
async function post(path,body){const r=await fetch(path,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});return{ok:r.ok,d:await r.json().catch(()=>({success:false}))}}
/* Home Assistant */
async function loadHa(){try{const r=await fetch('/api/ha',{cache:'no-store'});const d=await r.json();if(!r.ok)throw Error();$('ha-url').value=d.url||'';haTok=!!d.token_configured;status('ha-status',haTok?T('ha_tok_yes'):T('ha_tok_no'),false)}catch(e){status('ha-status',T('ha_load_fail'),false)}}
async function haSend(path){const test=path.endsWith('/test');$('ha-test').disabled=$('ha-save').disabled=true;status('ha-status',T('working'),false);
try{const x=await post(path,{url:$('ha-url').value.trim(),token:$('ha-token').value});if(!x.ok||!x.d.success)throw Error();status('ha-status',test?T('ha_ok_test'):T('ha_ok_save'),true);if(!test){$('ha-token').value='';haTok=true}}
catch(e){status('ha-status',test?T('ha_fail_test'):T('ha_fail_save'),false)}finally{$('ha-test').disabled=$('ha-save').disabled=false}}
$('ha-test').onclick=()=>haSend('/api/ha/test');$('ha-form').onsubmit=e=>{e.preventDefault();haSend('/api/ha/save')};
/* radio */
function err(s){return(L[lang].e&&L[lang].e[s])||s||''}
function showList(){const ul=$('r-list');ul.textContent='';if(!stations.length){const li=document.createElement('li');li.textContent=T('r_none');ul.appendChild(li);return}
for(const s of stations){const li=document.createElement('li'),box=document.createElement('div'),b=document.createElement('b'),u=document.createElement('span'),x=document.createElement('button');b.textContent=s.name;u.textContent=s.url;box.append(b,u);x.className='del';x.textContent=T('del');x.onclick=()=>delStation(s.id);li.append(box,x);ul.appendChild(li)}}
async function loadRadio(){try{const r=await fetch('/api/radio',{cache:'no-store'});const d=await r.json();if(!r.ok||!d.success)throw Error();stations=d.stations;showList()}catch(e){status('r-status',T('r_sd'),false)}}
async function delStation(id){const x=await post('/api/radio/delete',{id});status('r-status',x.d.success?T('r_gone'):T('r_fail')+err(x.d.error),x.d.success);loadRadio()}
$('radio-form').onsubmit=async e=>{e.preventDefault();$('r-add').disabled=true;status('r-status','…',false);
try{const x=await post('/api/radio/add',{name:$('r-name').value,url:$('r-url').value});if(x.d.success){$('r-name').value='';$('r-url').value='';status('r-status',T('r_saved'),true)}else status('r-status',T('r_fail')+err(x.d.error),false)}
catch(x){status('r-status',T('r_fail'),false)}finally{$('r-add').disabled=false;loadRadio()}};
/* weather */
function showWeather(){const d=wInfo;if(!d)return;$('w-del').disabled=!d.key_configured;if(!d.key_configured){status('w-status',T('w_no'),false);return}
const c=d.status;let s=T('w_yes')+T(d.selected?'w_sel':'w_unsel');if(c)s+=c===200?T('w_ok'):c===403?T('w_403'):c===429?T('w_429'):c===-1?T('w_net'):c===-2?T('w_bad'):T('w_http')+c+'.';status('w-status',s,c===200)}
async function loadWeather(){try{const r=await fetch('/api/weather',{cache:'no-store'});if(!r.ok)throw Error();wInfo=await r.json();showWeather()}catch(e){status('w-status',T('ha_load_fail'),false)}}
async function sendKey(key){$('w-save').disabled=$('w-del').disabled=true;status('w-status',T('working'),false);let ok=false;
try{const x=await post('/api/weather',{key});ok=x.ok&&x.d.success}catch(e){}
$('w-save').disabled=$('w-del').disabled=false;if(!ok){status('w-status',T('w_fail'),false);return}
$('w-key').value='';status('w-status',T(key?'w_saved':'w_gone'),true);setTimeout(loadWeather,key?8000:1500)}
$('w-form').onsubmit=e=>{e.preventDefault();const k=$('w-key').value.trim();if(k)sendKey(k)};$('w-del').onclick=()=>sendKey('');
/* start */
$('l-ru').onclick=()=>setLang('ru');$('l-en').onclick=()=>setLang('en');
$('t-ha').onclick=()=>setTab('ha');$('t-radio').onclick=()=>setTab('radio');$('t-weather').onclick=()=>setTab('weather');$('t-files').onclick=()=>{location.href='/music#files'};$('t-lists').onclick=()=>{location.href='/music#lists'};$('t-texts').onclick=()=>{location.href='/music#texts'};$('t-notes').onclick=()=>{location.href='/music#notes'};
apply();loadHa();
setTab((location.hash==='#radio'||location.pathname==='/radio')?'radio':location.hash==='#weather'?'weather':'ha');
</script></body></html>)HTML";

void LogMemory(const char* stage) {
    ESP_LOGI(TAG,
             "HA_SETTINGS_MEM stage=%s internal_free=%u internal_largest=%u dma_free=%u dma_largest=%u min=%u",
             stage,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
}

bool ReadBody(httpd_req_t* request, std::string& body) {
    if (request->content_len <= 0 || request->content_len > static_cast<int>(kMaxRequestBody)) return false;
    body.resize(static_cast<size_t>(request->content_len));
    size_t received = 0;
    while (received < body.size()) {
        int count = httpd_req_recv(request, body.data() + received, body.size() - received);
        if (count <= 0) { body.clear(); return false; }
        received += static_cast<size_t>(count);
    }
    return true;
}

bool GetString(cJSON* root, const char* name, std::string& value, size_t max_length, bool required) {
    cJSON* item = cJSON_GetObjectItemCaseSensitive(root, name);
    if (!item) return !required;
    if (!cJSON_IsString(item) || item->valuestring == nullptr || std::strlen(item->valuestring) > max_length) return false;
    value = item->valuestring;
    return true;
}

esp_err_t SendJson(httpd_req_t* request, const char* json, const char* status = "200 OK") {
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_status(request, status);
    return httpd_resp_sendstr(request, json);
}

esp_err_t SendError(httpd_req_t* request, const char* status, const char* message) {
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_status(request, status);
    return httpd_resp_sendstr(request, message);
}


esp_err_t HandleRadioPage(httpd_req_t* request) {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, kPortalHtml, HTTPD_RESP_USE_STRLEN);   // the same page, it opens on the Radio tab
}

esp_err_t HandleRadioList(httpd_req_t* request) {
    std::vector<ManualStation> stations;
    if (!ManualRadio::GetInstance().List(stations)) {
        return SendJson(request, "{\"success\":false,\"error\":\"sd_card\"}", "503 Service Unavailable");
    }
    cJSON* root = cJSON_CreateObject();
    cJSON* list = cJSON_AddArrayToObject(root, "stations");
    cJSON_AddBoolToObject(root, "success", true);
    for (const auto& station : stations) {
        cJSON* item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "id", station.id.c_str());
        cJSON_AddStringToObject(item, "name", station.name.c_str());
        cJSON_AddStringToObject(item, "url", station.url.c_str());
        cJSON_AddItemToArray(list, item);
    }
    char* rendered = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!rendered) return SendError(request, "500 Internal Server Error", "{\"success\":false,\"error\":\"out_of_memory\"}");
    esp_err_t result = SendJson(request, rendered);
    free(rendered);
    return result;
}

esp_err_t SendRadioResult(httpd_req_t* request, const std::string& error, const std::string& id = "") {
    cJSON* root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "success", error.empty());
    if (!error.empty()) cJSON_AddStringToObject(root, "error", error.c_str());
    if (!id.empty()) cJSON_AddStringToObject(root, "id", id.c_str());
    char* rendered = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!rendered) return SendError(request, "500 Internal Server Error", "{\"success\":false,\"error\":\"out_of_memory\"}");
    esp_err_t result = SendJson(request, rendered, error.empty() ? "200 OK" : "400 Bad Request");
    free(rendered);
    return result;
}

esp_err_t HandleRadioAdd(httpd_req_t* request) {
    std::string body;
    if (!ReadBody(request, body)) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_body\"}");
    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_json\"}");
    }
    std::string name, url;
    const bool valid = GetString(root, "name", name, 4 * ManualRadio::kMaxNameBytes, true) &&
                       GetString(root, "url", url, 2 * ManualRadio::kMaxUrlBytes, true);
    cJSON_Delete(root);
    if (!valid) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_fields\"}");
    std::string id;
    const std::string error = ManualRadio::GetInstance().Add(name, url, id);
    return SendRadioResult(request, error, id);
}

esp_err_t HandleRadioDelete(httpd_req_t* request) {
    std::string body;
    if (!ReadBody(request, body)) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_body\"}");
    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_json\"}");
    }
    std::string id;
    const bool valid = GetString(root, "id", id, 32, true);
    cJSON_Delete(root);
    if (!valid) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_fields\"}");
    return SendRadioResult(request, ManualRadio::GetInstance().Remove(id));
}

// The key itself is never returned.
esp_err_t HandleWeatherGet(httpd_req_t* request) {
    auto& weather = WeatherService::GetInstance();
    char json[96];
    snprintf(json, sizeof(json), "{\"key_configured\":%s,\"selected\":%s,\"status\":%d}",
             weather.HasYandexKey() ? "true" : "false", weather.GetSelectedProvider() == 2 ? "true" : "false",
             weather.GetYandexStatus());
    return SendJson(request, json);
}

// {"key":"..."} saves the Yandex key, an empty one removes it.
esp_err_t HandleWeatherSave(httpd_req_t* request) {
    std::string body;
    if (!ReadBody(request, body)) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_body\"}");
    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    std::string key;
    const bool valid = cJSON_IsObject(root) && GetString(root, "key", key, WeatherService::kMaxYandexKeyLength, true);
    cJSON_Delete(root);
    if (!valid || !WeatherService::GetInstance().SetYandexKey(key)) {
        return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_key\"}");
    }
    return SendJson(request, "{\"success\":true}");
}

} // namespace

HomeAssistantSettingsServer& HomeAssistantSettingsServer::GetInstance() {
    static HomeAssistantSettingsServer instance;
    return instance;
}

void HomeAssistantSettingsServer::Start() {
    if (!WifiManager::GetInstance().IsConnected()) return;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (server_ != nullptr || starting_) return;
        starting_ = true;
        stop_requested_ = false;
    }

    LogMemory("before_start");
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.task_priority = 2;
    config.max_open_sockets = 4;
    config.max_uri_handlers = 10 + fnk_web_files::kHandlers;
    // File uploads and folder listings go through FATFS in the handlers.
    config.stack_size = 6144;
    config.lru_purge_enable = true;

    httpd_handle_t handle = nullptr;
    if (httpd_start(&handle, &config) != ESP_OK) {
        std::lock_guard<std::mutex> lock(mutex_);
        starting_ = false;
        ESP_LOGE(TAG, "Failed to start Home Assistant settings server");
        return;
    }

    const httpd_uri_t handlers[] = {
        {.uri = "/", .method = HTTP_GET, .handler = HandleIndex, .user_ctx = this},
        {.uri = "/api/ha", .method = HTTP_GET, .handler = HandleGetConfig, .user_ctx = this},
        {.uri = "/api/ha/test", .method = HTTP_POST, .handler = HandleTest, .user_ctx = this},
        {.uri = "/api/ha/save", .method = HTTP_POST, .handler = HandleSave, .user_ctx = this},
        {.uri = "/radio", .method = HTTP_GET, .handler = HandleRadioPage, .user_ctx = nullptr},
        {.uri = "/api/radio", .method = HTTP_GET, .handler = HandleRadioList, .user_ctx = nullptr},
        {.uri = "/api/radio/add", .method = HTTP_POST, .handler = HandleRadioAdd, .user_ctx = nullptr},
        {.uri = "/api/radio/delete", .method = HTTP_POST, .handler = HandleRadioDelete, .user_ctx = nullptr},
        {.uri = "/api/weather", .method = HTTP_GET, .handler = HandleWeatherGet, .user_ctx = nullptr},
        {.uri = "/api/weather", .method = HTTP_POST, .handler = HandleWeatherSave, .user_ctx = nullptr},
    };
    bool registration_failed = false;
    for (const auto& handler : handlers) {
        if (httpd_register_uri_handler(handle, &handler) != ESP_OK) {
            registration_failed = true;
            break;
        }
    }
    if (!registration_failed && !fnk_web_files::Register(handle)) registration_failed = true;

    bool should_stop = registration_failed || !WifiManager::GetInstance().IsConnected();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        should_stop = should_stop || stop_requested_;
        starting_ = false;
        if (!should_stop) server_ = handle;
    }

    if (should_stop) {
        httpd_stop(handle);
        if (registration_failed) ESP_LOGE(TAG, "Failed to register Home Assistant settings endpoint");
        return;
    }

    ESP_LOGI(TAG, "Home Assistant settings server started at http://%s/", WifiManager::GetInstance().GetIpAddress().c_str());
    LogMemory("after_start");
}

void HomeAssistantSettingsServer::Stop() {
    httpd_handle_t handle = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_requested_ = true;
        handle = server_;
        server_ = nullptr;
    }
    if (handle != nullptr) {
        httpd_stop(handle);
        ESP_LOGI(TAG, "Home Assistant settings server stopped");
        LogMemory("after_stop");
    }
}

bool HomeAssistantSettingsServer::IsRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return server_ != nullptr;
}

esp_err_t HomeAssistantSettingsServer::HandleIndex(httpd_req_t* request) {
    return static_cast<HomeAssistantSettingsServer*>(request->user_ctx)->SendIndex(request);
}

esp_err_t HomeAssistantSettingsServer::HandleGetConfig(httpd_req_t* request) {
    return static_cast<HomeAssistantSettingsServer*>(request->user_ctx)->SendConfig(request);
}

esp_err_t HomeAssistantSettingsServer::HandleTest(httpd_req_t* request) {
    return static_cast<HomeAssistantSettingsServer*>(request->user_ctx)->TestConfig(request);
}

esp_err_t HomeAssistantSettingsServer::HandleSave(httpd_req_t* request) {
    return static_cast<HomeAssistantSettingsServer*>(request->user_ctx)->SaveConfig(request);
}

esp_err_t HomeAssistantSettingsServer::SendIndex(httpd_req_t* request) {
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, kPortalHtml, HTTPD_RESP_USE_STRLEN);
}

esp_err_t HomeAssistantSettingsServer::SendConfig(httpd_req_t* request) {
    auto config = HomeAssistant::GetInstance().GetConfigSnapshot();
    cJSON* root = cJSON_CreateObject();
    if (!root) return SendError(request, "500 Internal Server Error", "{\"error\":\"out_of_memory\"}");
    cJSON_AddStringToObject(root, "url", config.url.c_str());
    cJSON_AddBoolToObject(root, "token_configured", !config.token.empty());
    char* rendered = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!rendered) return SendError(request, "500 Internal Server Error", "{\"error\":\"out_of_memory\"}");
    esp_err_t result = SendJson(request, rendered);
    free(rendered);
    return result;
}

esp_err_t HomeAssistantSettingsServer::TestConfig(httpd_req_t* request) {
    std::string body;
    if (!ReadBody(request, body)) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_body\"}");

    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_json\"}");
    }
    std::string url;
    std::string token;
    bool valid = GetString(root, "url", url, kMaxUrlLength, false) && GetString(root, "token", token, kMaxTokenLength, false);
    cJSON_Delete(root);
    if (!valid) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_config\"}");

    LogMemory("before_test");
    bool success = HomeAssistant::GetInstance().TestConnection(url, token);
    LogMemory("after_test");
    return SendJson(request, success ? "{\"success\":true}" : "{\"success\":false,\"error\":\"connection_failed\"}",
                    success ? "200 OK" : "502 Bad Gateway");
}

esp_err_t HomeAssistantSettingsServer::SaveConfig(httpd_req_t* request) {
    std::string body;
    if (!ReadBody(request, body)) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_body\"}");

    cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"invalid_json\"}");
    }
    std::string url;
    std::string token;
    bool valid = GetString(root, "url", url, kMaxUrlLength, true) && GetString(root, "token", token, kMaxTokenLength, false);
    cJSON_Delete(root);
    if (!valid || url.empty()) return SendError(request, "400 Bad Request", "{\"success\":false,\"error\":\"url_required\"}");

    auto current = HomeAssistant::GetInstance().GetConfigSnapshot();
    if (token.empty()) token = current.token;
    HomeAssistant::GetInstance().SetConfig(url, token);
    LogMemory("after_save");
    return SendJson(request, "{\"success\":true}");
}
