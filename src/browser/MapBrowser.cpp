/*
 *   FlightMap - X-Plane 12 Standalone Electronic Flight Bag
 *   Copyright (C) 2024-2026 FlightMap Contributors
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "browser/MapBrowser.h"
#include "core/Log.h"

#include <algorithm>

#ifdef BUILD_XPLM_PLUGIN
#include <XPLMUtilities.h>
#endif

namespace flightmap {

MapBrowser::MapBrowser() = default;

MapBrowser::~MapBrowser() {
    destroy();
}

bool MapBrowser::create() {
#ifdef BUILD_XPLM_PLUGIN
    int screenLeft, screenTop, screenRight, screenBottom;
    XPLMGetScreenBoundsGlobal(&screenLeft, &screenTop, &screenRight, &screenBottom);
    int screenW = screenRight - screenLeft;
    int screenH = screenTop - screenBottom;

    windowWidth_ = std::min(1024, std::max(400, screenW - 200));
    windowHeight_ = std::min(720, std::max(300, screenH - 200));

    int winX = screenLeft + (screenW - windowWidth_) / 2;
    int winY = screenTop - (screenH - windowHeight_) / 2;

    FM_LOG("Creating browser window at (%d,%d) size %dx%d (screen %dx%d)",
           winX, winY, windowWidth_, windowHeight_, screenW, screenH);

    XPLMCreateWindow_t params = {};
    params.structSize = sizeof(params);
    params.left = winX;
    params.top = winY;
    params.right = winX + windowWidth_;
    params.bottom = winY - windowHeight_;
    params.visible = 1;
    params.refcon = reinterpret_cast<void*>(this);
    params.layer = xplm_WindowLayerFloatingWindows;
    params.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
#if defined(XPLM440)
    params.contentType = xplm_WindowContentTypeBrowser;
    params.browserLoadFinishedFunc = browserLoadFinishedCallback;
    params.browserLoadErrorFunc = browserLoadErrorCallback;
#else
    FM_LOG("MapBrowser: SDK does not support browser windows (XPLM440 required)");
    return false;
#endif

    windowId_ = XPLMCreateWindowEx(&params);
    if (!windowId_) {
        FM_LOG("Failed to create browser window!");
        return false;
    }

    XPLMSetWindowPositioningMode(windowId_, xplm_WindowPositionFree, -1);
    XPLMSetWindowTitle(windowId_, "FlightMap");

    // Page and API are both served by the embedded HTTP server
    std::string url = "http://127.0.0.1:" + std::to_string(httpPort_) + "/index.html";
    XPLMWindowSetURL(windowId_, url.c_str());

    visible_ = true;
    FM_LOG("Browser window created, loading %s", url.c_str());
    return true;
#else
    FM_LOG("MapBrowser: XPLM not available");
    return false;
#endif
}

void MapBrowser::destroy() {
#ifdef BUILD_XPLM_PLUGIN
    if (windowId_) {
        XPLMDestroyWindow(windowId_);
        windowId_ = nullptr;
    }
#endif
    visible_ = false;
}

void MapBrowser::show() {
    visible_ = true;
#ifdef BUILD_XPLM_PLUGIN
    if (windowId_) XPLMSetWindowIsVisible(windowId_, 1);
#endif
}

void MapBrowser::hide() {
    visible_ = false;
#ifdef BUILD_XPLM_PLUGIN
    if (windowId_) XPLMSetWindowIsVisible(windowId_, 0);
#endif
}

void MapBrowser::toggle() {
#ifdef BUILD_XPLM_PLUGIN
    if (windowId_) {
        int xpVis = XPLMGetWindowIsVisible(windowId_);
        if (xpVis && !visible_) visible_ = true;
        if (!xpVis && visible_) visible_ = false;
    }
#endif
    if (visible_) hide(); else show();
}

void MapBrowser::executeJavaScript(const std::string& code) {
#ifdef BUILD_XPLM_PLUGIN
#if defined(XPLM440)
    if (windowId_ && !code.empty()) {
        XPLMWindowInjectScript(windowId_, code.c_str());
    }
#else
    (void)code;
#endif
#else
    (void)code;
#endif
}

void MapBrowser::setWindowSize(int width, int height) {
    windowWidth_ = width;
    windowHeight_ = height;
#ifdef BUILD_XPLM_PLUGIN
    if (windowId_) {
        int left, top, right, bottom;
        XPLMGetWindowGeometry(windowId_, &left, &top, &right, &bottom);
        XPLMSetWindowGeometry(windowId_, left, top, left + width, top - height);
    }
#endif
}

void MapBrowser::getWindowSize(int& width, int& height) const {
    width = windowWidth_;
    height = windowHeight_;
}

void MapBrowser::update() {
}

#ifdef BUILD_XPLM_PLUGIN
void MapBrowser::browserLoadFinishedCallback(XPLMWindowID window, const char* url, void* refcon) {
    (void)window;
    auto* self = reinterpret_cast<MapBrowser*>(refcon);
    FM_LOG("Browser load finished: %s", url ? url : "");
    if (self && self->pageReadyCb_) {
        self->pageReadyCb_();
    }
}

void MapBrowser::browserLoadErrorCallback(XPLMWindowID window, const char* url,
                                          const char* error, void* refcon) {
    (void)window;
    (void)refcon;
    FM_LOG("Browser load error: %s url=%s", error ? error : "(null)", url ? url : "");
}
#endif

} // namespace flightmap
