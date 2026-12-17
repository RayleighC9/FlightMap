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

#pragma once

#include <string>
#include <functional>

#ifdef BUILD_XPLM_PLUGIN
#include <XPLMDisplay.h>
#else
typedef void* XPLMWindowID;
#endif

namespace flightmap {

class MapBrowser {
public:
    MapBrowser();
    ~MapBrowser();

    bool create();
    void destroy();
    void show();
    void hide();
    void toggle();
    bool isVisible() const { return visible_; }

    void setWebRoot(const std::string& path) { webRoot_ = path; }
    void setHttpPort(int port) { httpPort_ = port; }

    // Set callback to push stats after page loads
    void setOnPageReady(std::function<void()> cb) { pageReadyCb_ = std::move(cb); }

    // Run a JS snippet in the browser window's main frame
    void executeJavaScript(const std::string& code);

    void setWindowSize(int width, int height);
    void getWindowSize(int& width, int& height) const;

    void update();

private:
    bool visible_ = false;
    void* windowId_ = nullptr;

    int windowWidth_ = 1024;
    int windowHeight_ = 720;
    int httpPort_ = 15000;

    std::string webRoot_;
    std::function<void()> pageReadyCb_;

#ifdef BUILD_XPLM_PLUGIN
    static void browserLoadFinishedCallback(XPLMWindowID window, const char* url, void* refcon);
    static void browserLoadErrorCallback(XPLMWindowID window, const char* url,
                                         const char* error, void* refcon);
#endif
};

} // namespace flightmap
