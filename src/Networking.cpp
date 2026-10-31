#include "Networking.h"

#include "GUI.h"
#include "favicon.ico.gz.h"

#include "RNGBridgeUI/cpp/index.html.gz.h"

void Networking::initWifi()
{
    if (isInitialized)
    {
        RS_DEBUGLN(F("[Networking] Wifi already initialized, should not be called again"));
        return;
    }
    else if (WiFi.status() == WL_CONNECTED)
    {
        RS_DEBUGLN(F("[Networking] Wifi auto connected"));
        WiFi.setAutoReconnect(true);
        isInitialized = true;
    }

    NetworkConfig& wifi = config.getNetworkConfig();

    // Does not work without issues
    // if (wifi.apEnabled && wifi.clientEnabled)
    //{
    //    WiFi.mode(WIFI_AP_STA);
    //}
    if (wifi.clientEnabled && !isInitialized)
    {
        RS_DEBUGLN(F("[Networking] Init wifi client"));
        startClient();
    }
    else if (wifi.apEnabled)
    {
        RS_DEBUGLN(F("[Networking] Init wifi AP"));
        startAccessPoint();
    }

    isInitialized = true;
}

void Networking::initServer(OutputControl& outputs)
{
    // Handle EventSource
    es.onConnect([this](AsyncEventSourceClient* client) {
        RS_DEBUGF("[Networking] ES[%s] connect\n", client->client()->remoteIP().toString().c_str());

        JsonDocument output;
        auto&& obj = output.to<JsonObject>();

        getStatusJsonString(obj);

        String buffer;
        buffer.reserve(measureJson(output));
        serializeJson(output, buffer);

        client->send(buffer.c_str(), "status");
    });
    server.addHandler(&es);

    // Handle binary software updates
    server.on(
        "/ota", HTTP_POST, [this](AsyncWebServerRequest* request) { handleOTAResult(request); },
        [this](AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len,
            bool final) { handleOTAUpload(request, filename, index, data, len, final); });

    // Handle configuration
    server.on("/api/config", HTTP_GET, [this](AsyncWebServerRequest* r) { handleConfigApiGet(r); });
    AsyncCallbackJsonWebHandler* handlerSetConfig = new AsyncCallbackJsonWebHandler("/api/config",
        [this](AsyncWebServerRequest* request, JsonVariant& json) { handleConfigApiPost(request, json); });
    server.addHandler(handlerSetConfig);

    // Handle control
    AsyncCallbackJsonWebHandler* handlerControl = new AsyncCallbackJsonWebHandler(
        "/api/control", [this, &outputs](AsyncWebServerRequest* request, JsonVariant& json) {
            handleRenogyApi(request, json, outputs);
        });
    server.addHandler(handlerControl);

    // Handle raw device data
    server.on("/api/diagnostics", HTTP_GET, [this](AsyncWebServerRequest* r) { handleDiagnosticsApiGet(r); });

    // Handle state
    server.on("/api/state", HTTP_GET, [this](AsyncWebServerRequest* r) { handleStateApiGet(r); });

    // Serve UI
    server.on("/", HTTP_GET, [this](AsyncWebServerRequest* r) { handleIndex(r); });

    // Serve favicon
    server.on("/favicon.ico", [](AsyncWebServerRequest* r) {
        AsyncWebServerResponse* response
            = r->beginResponse_P(200, "image/x-icon", favicon_ico_gz_start, favicon_ico_gz_size);
        response->addHeader("Content-Encoding", "gzip");
        r->send(response);
    });

    // captive portal
    auto handleCaptivePortal = [this](AsyncWebServerRequest* request) { captivePortal(request); };
    // Android captive portal. Maybe not needed. Might be handled by notFound handler.
    // server.on("/generate_204", HTTP_GET, handleCaptivePortal);
    // Microsoft captive portal. Maybe not needed. Might be handled by notFound handler.
    // server.on("/fwlink", HTTP_GET, handleCaptivePortal);
    server.onNotFound(handleCaptivePortal);

    server.begin();

    RS_DEBUGLN(F("[Networking] Server setup"));
}

void Networking::init(OutputControl& outputs)
{
    if (!isInitialized)
    {
        initWifi();
        initServer(outputs);
    }
}

void Networking::getStatusJsonString(JsonObject& output)
{
    auto&& networking = output["network"].to<JsonObject>();

    bool client_enabled = config.getNetworkConfig().clientEnabled;

    auto&& wifi_client = networking["wifi_client"].to<JsonObject>();
    wifi_client["status"] = client_enabled ? (WiFi.isConnected() ? "connected" : "enabled") : "disabled";
    wifi_client["ip"] = WiFi.localIP().toString();
    wifi_client["netmask"] = WiFi.subnetMask().toString();
    wifi_client["dns"] = WiFi.dnsIP().toString();

    auto&& wifi_ap = networking["wifi_ap"].to<JsonObject>();
    wifi_ap["status"] = (client_enabled && !fallbackAp) ? "disabled" : "enabled";
    wifi_ap["ip"] = WiFi.softAPIP().toString();
}

void Networking::handleOTAUpload(
    AsyncWebServerRequest* request, const String& filename, size_t index, uint8_t* data, size_t len, bool final)
{
    if (!index)
    {
        RS_DEBUGLN(F("[OTA] UploadStart"));
        otaError.clear();
        if (Update.isRunning())
        {
            // A previous upload was aborted, without this no update is possible until the next restart
            Update.end();
        }
// calculate sketch space required for the update, for ESP32 use the max constant
#if defined(ESP32)
        if (!Update.begin(UPDATE_SIZE_UNKNOWN))
#else
        const uint32_t maxSketchSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
        if (!Update.begin(maxSketchSpace))
#endif
        {
            // start with max available size
            setOTAError();
        }
#if defined(ESP8266)
        Update.runAsync(true);
#endif
    }

    if (len && otaError.isEmpty())
    {
        const size_t written = Update.write(data, len);
        if (written != len)
        {
            setOTAError();
            return;
        }
        es.send(String(index + written, 10).c_str(), "ota");
    }

    // if the final flag is set then this is the last frame of data
    if (final && otaError.isEmpty())
    {
        if (Update.end(true))
        {
            // true to set the size to the current progress
            RS_DEBUGLN(F("[OTA] Update Success, \nRebooting..."));
            restartESP = true;
        }
        else
        {
            setOTAError();
        }
    }
}

void Networking::setOTAError()
{
    otaError = Update.getErrorString();
    if (otaError.isEmpty())
    {
        otaError = F("Unknown error");
    }
    RS_DEBUGF("[OTA] Update failed: %s\n", otaError.c_str());
}

void Networking::handleOTAResult(AsyncWebServerRequest* request)
{
    if (restartESP)
    {
        request->send(200, "text/plain", "OK");
        return;
    }
    request->send(500, "text/plain", otaError.isEmpty() ? String(F("No software received")) : otaError);
}

void Networking::handleIndex(AsyncWebServerRequest* request)
{
    AsyncWebServerResponse* response
        = request->beginResponse_P(200, F("text/html"), index_html_gz_start, index_html_gz_size);
    response->addHeader(F("Content-Encoding"), F("gzip"));
    request->send(response);
}

void Networking::handleConfigApiGet(AsyncWebServerRequest* request)
{
    String buffer;
    buffer.reserve(512);
    JsonDocument document;
    config.createJson(document);

    auto&& wifi = document["wifi"];
    wifi.remove("client_password");
    wifi.remove("ap_password");
    wifi["client_has_password"] = config.getNetworkConfig().clientPassword.length() != 0;
    wifi["ap_has_password"] = config.getNetworkConfig().apPassword.length() != 0;
    auto&& mqtt = document["mqtt"];
    mqtt.remove("password");
    mqtt["has_password"] = config.getMqttConfig().password.length() != 0;

    serializeJson(document, buffer);

    request->send(200, "application/json", buffer);
}

void Networking::handleConfigApiPost(AsyncWebServerRequest* request, JsonVariant& json)
{
    RS_DEBUGLN(F("[Networking] Received new config"));

#ifdef DEBUG_CONFIG
    String jsonstr;
    jsonstr.reserve(measureJsonPretty(json));
    serializeJsonPretty(json, jsonstr);
    RS_DEBUGLN(jsonstr);
#endif

    JsonObject&& data = json.as<JsonObject>();

    NetworkConfig& wifi = config.getNetworkConfig();
    bool changed = wifi.tryUpdate(data["wifi"]);

    MqttConfig& mqtt = config.getMqttConfig();
    changed |= mqtt.tryUpdate(data["mqtt"]);

    PVOutputConfig& pvo = config.getPvoutputConfig();
    changed |= pvo.tryUpdate(data["pvo"]);

    DeviceConfig& dev = config.getDeviceConfig();
    changed |= dev.tryUpdate(data["dev"]);

    if (changed)
    {
        config.saveConfig();
    }
    else
    {
        RS_DEBUGLN(F("[Networking] Config did not change"));
    }

    AsyncWebServerResponse* response = request->beginResponse(200, "text/plain", "OK");
    request->send(response);

    if (changed)
    {
        restartESP = true;
    }
}

void Networking::handleRenogyApi(AsyncWebServerRequest* request, JsonVariant& json, OutputControl& outputs)
{
    JsonObject&& data = json.as<JsonObject>();

    bool success = false;
    if (data.containsKey("load"))
    {
        const bool enabled = data["load"];
        outputs.enableLoad(enabled);
        success = true;
    }

    if (data.containsKey("out1"))
    {
        const bool enabled = data["out1"];
        outputs.enableOut1(enabled);
        success = true;
    }

    if (data.containsKey("out2"))
    {
        const bool enabled = data["out2"];
        outputs.enableOut2(enabled);
        success = true;
    }

    if (data.containsKey("out3"))
    {
        const bool enabled = data["out3"];
        outputs.enableOut3(enabled);
        success = true;
    }

    if (success)
    {
        AsyncWebServerResponse* response = request->beginResponse(200, "text/plain", "OK");
        request->send(response);
        return;
    }

    AsyncWebServerResponse* response
        = request->beginResponse(400, "text/plain", "JSON does not contain `load`, `out1`, `out2` or `out3` key");
    request->send(response);
}

void Networking::handleDiagnosticsApiGet(AsyncWebServerRequest* request)
{
    JsonDocument json;
    json["version"] = SOFTWARE_VERSION;
    json["type"] = DeviceTypeToString(config.getDeviceConfig().type);
    if (_diagnosticsProvider)
    {
        _diagnosticsProvider(json);
    }
    String buffer;
    serializeJson(json, buffer);
    request->send(200, "application/json", buffer);
}

void Networking::handleStateApiGet(AsyncWebServerRequest* request)
{
    request->send(200, "application/json", GUI::status);
}

bool Networking::isIp(const String& str)
{
    for (size_t i = 0; i < str.length(); i++)
    {
        int c = str.charAt(i);
        if (c != '.' && (c < '0' || c > '9'))
        {
            return false;
        }
    }
    return true;
}

void Networking::update()
{
    // handle DNS
    dnsServer.processNextRequest();

    if (restartESP)
    {
        if (_rebootHandler)
        {
            _rebootHandler();
        }
        else
        {
            ESP.restart();
        }
    }

    updateClient();

    if (WiFi.isConnected())
    {
        RSBridge::rssi = RSBridge::rssi * 0.7f + WiFi.RSSI() * 0.3f;
    }

    if (es.count())
    {
        es.send(GUI::status.c_str(), "status");
        // RS_DEBUGF("[Networking] AVG ES packages %d\n", es.avgPacketsWaiting());
    }
}

void Networking::setRebootHandler(RebootHandler handler)
{
    _rebootHandler = handler;
}

bool Networking::captivePortal(AsyncWebServerRequest* request)
{
    if (ON_STA_FILTER(request))
    {
        // RS_DEBUGLN(F("[Networking] Captive STA Filter"));
        return false; // only serve captive portal in AP mode
    }
    if (!request->hasHeader("Host"))
    {
        // RS_DEBUGLN(F("[Networking] Captive Host header missing"));
        return false;
    }
    const String hostHeader = request->getHeader("Host")->value();
    if (isIp(hostHeader) || hostHeader.indexOf(HOSTNAME) >= 0)
    {
        // RS_DEBUG(F("[Networking] Captive Host Filter: ");
        // RS_DEBUGLN(hostHeader);
        return false;
    }

    RS_DEBUGLN(F("[Networking] Captive portal"));
    AsyncWebServerResponse* response = request->beginResponse(302);
    response->addHeader(F("Location"), F("http://192.168.4.1"));
    request->send(response);
    return true;
}

bool Networking::handleClientFailsafe()
{
    const unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED)
    {
        RS_DEBUG('.');
        delay(250);
        if (millis() - start > 15000)
        {
            RS_DEBUGLN(F("\n[Networking] Failed, enabling AP and retrying client in background"));

            // Keep the client enabled so it can connect once the network comes up (e.g. router still booting).
            // Reconnects are done periodically by updateClient, as constant scanning disturbs the AP.
            WiFi.setAutoReconnect(false);
            startAccessPoint(false, true);
            fallbackAp = true;
            lastReconnect = millis();
            return false;
        }
    }
    return true;
}

void Networking::startClient()
{
    RS_DEBUGLN(F("[Networking] Using wifi in client mode"));

    const NetworkConfig& wifi = config.getNetworkConfig();

    if (!wifi.dhcpEnabled)
    {
        RS_DEBUGLN(F("[Networking] Using static ip"));
        if (!WiFi.config(wifi.clientIp, wifi.clientGateway, wifi.clientMask, wifi.clientDns))
        {
            RS_DEBUGLN(F("[Networking] STA Failed to configure"));
        }
    }
    else
    {
        RS_DEBUGLN(F("[Networking] Using DHCP"));
    }

    WiFi.persistent(true);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(wifi.clientSsid, wifi.clientPassword);
    RS_DEBUG(F("[Networking] Connecting to WiFi .."));

    if (handleClientFailsafe())
    {
        RS_DEBUG(F("Connected: "));
        RS_DEBUGLN(WiFi.localIP());

        WiFi.setAutoConnect(false);

        RSBridge::rssi = WiFi.RSSI();
    }
}

void Networking::startAccessPoint(bool persistent, bool keepClient)
{
    const NetworkConfig& wifi = config.getNetworkConfig();

    RS_DEBUGLN(F("[Networking] Using wifi in ap mode"));

    WiFi.persistent(persistent);

    WiFi.mode(keepClient ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAPConfig(AP_IP, AP_IP, AP_NETMASK);

    if (wifi.apPassword.length() == 0)
    {
        WiFi.softAP(wifi.apSsid);
        RS_DEBUGLN(F("[Networking] Starting open AP"));
    }
    else
    {
        WiFi.softAP(wifi.apSsid, wifi.apPassword);
        RS_DEBUGLN(F("[Networking] Starting protected AP"));
    }

    // captive portal
    RS_DEBUGLN(F("[Networking] Starting DNS server"));
    dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
    dnsServer.start(53, "*", WiFi.softAPIP());
}

void Networking::updateClient()
{
    if (!config.getNetworkConfig().clientEnabled)
    {
        return;
    }

    const uint32_t now = millis();

    if (WiFi.isConnected())
    {
        lastReconnect = now;

        if (fallbackAp)
        {
            RS_DEBUG(F("[Networking] Client connected, closing fallback AP: "));
            RS_DEBUGLN(WiFi.localIP());

            fallbackAp = false;
            dnsServer.stop();
            WiFi.softAPdisconnect(true);
            WiFi.setAutoReconnect(true);
            RSBridge::rssi = WiFi.RSSI();
        }
        return;
    }

    if (fallbackAp)
    {
        // Don't disturb the AP while someone is connected to it (e.g. to change the config)
        if (WiFi.softAPgetStationNum() > 0)
        {
            lastReconnect = now;
            return;
        }

        if (now - lastReconnect >= FALLBACK_RECONNECT_INTERVAL)
        {
            RS_DEBUGLN(F("[Networking] Retrying client connection"));
            lastReconnect = now;
            WiFi.reconnect();
        }
        return;
    }

    // Auto reconnect should handle short drops, but can get stuck after longer outages
    if (now - lastReconnect >= RECONNECT_INTERVAL)
    {
        RS_DEBUGLN(F("[Networking] Client still disconnected, forcing reconnect"));
        lastReconnect = now;
        WiFi.reconnect();
    }
}
