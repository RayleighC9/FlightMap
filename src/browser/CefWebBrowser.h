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
#include <cstdint>
#include <atomic>
#include <mutex>
#include <vector>

#ifdef CEF_AVAILABLE
#include "include/cef_base.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_render_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_display_handler.h"
#include "include/wrapper/cef_message_router.h"
#include "include/wrapper/cef_helpers.h"
#endif

namespace flightmap {

// Pixel data callback
using BrowserPaintCallback = std::function<void(const uint8_t* pixels, int width, int height)>;

// JS bridge callback: receives request JSON, returns response JSON
using JsRequestCallback = std::function<std::string(const std::string& requestJson)>;

// Callback fired when page finishes loading (main frame)
using PageReadyCallback = std::function<void()>;

/**
 * CEF browser wrapper with Off-Screen Rendering.
 *
 * Creates a CEF browser using X-Plane's already-initialized CEF context.
 * Renders web content to a pixel buffer via OnPaint callback.
 */
class CefWebBrowser {
public:
    CefWebBrowser();
    ~CefWebBrowser();

    // Create the browser (requires CEF to be already initialized by X-Plane)
    bool create(const std::string& url, int width, int height,
                BrowserPaintCallback paintCb);

    // Set JS bridge callback (call before create)
    void setJsCallback(JsRequestCallback cb) { jsCallback_ = std::move(cb); }

    // Execute JavaScript in the page
    void executeJavaScript(const std::string& code);

    // Callback when page finishes loading
    void setPageReadyCallback(PageReadyCallback cb) { pageReadyCb_ = std::move(cb); }

    // Navigate
    void loadUrl(const std::string& url);

    // Resize browser view
    void resize(int width, int height);

    // Focus
    void setFocus(bool focus);

    // Input forwarding
    void sendMouseMove(int x, int y);
    void sendMouseClick(int x, int y, int button, bool down, int clicks = 1);
    void sendMouseWheel(int x, int y, int deltaX, int deltaY);
    void sendKeyPress(int keyCode, bool down);
    void sendChar(char c);

    // Pump CEF message loop (call from flight loop, ~30Hz)
    static void pumpMessageLoop();

    // Cleanup
    void close();

    // Diagnostics
    void diagnose();

    // Popup state (for <select> dropdowns in OSR mode)
    bool hasPopup() const;
    struct PopupData {
        int x, y, w, h;
        const std::vector<uint8_t>* pixels;
    };
    PopupData getPopupData() const;

    bool isCreated() const { return browser_ != nullptr; }
    bool isLoading() const;

private:
#ifdef CEF_AVAILABLE
    // CEF client handler for OSR
    class ClientHandler : public CefClient,
                          public CefRenderHandler,
                          public CefLifeSpanHandler,
                          public CefLoadHandler,
                          public CefDisplayHandler {
        friend class CefWebBrowser;
    public:
        ClientHandler(CefWebBrowser* owner, BrowserPaintCallback cb,
                      int initialWidth, int initialHeight);

        // CefClient
        virtual CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
        virtual CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
        virtual CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
        virtual CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

        // CefRenderHandler
        virtual void GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) override;
        virtual void OnPaint(CefRefPtr<CefBrowser> browser, PaintElementType type,
                             const RectList& dirtyRects, const void* buffer,
                             int width, int height) override;
        virtual void OnAcceleratedPaint(CefRefPtr<CefBrowser> browser, PaintElementType type,
                                         const RectList& dirtyRects,
                                         void* shared_handle) override;
        virtual void OnPopupShow(CefRefPtr<CefBrowser> browser, bool show) override;
        virtual void OnPopupSize(CefRefPtr<CefBrowser> browser, const CefRect& rect) override;

        // CefLifeSpanHandler
        virtual void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
        virtual bool DoClose(CefRefPtr<CefBrowser> browser) override;
        virtual void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

        // CefLoadHandler
        virtual void OnLoadStart(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                                 TransitionType transitionType) override;
        virtual void OnLoadEnd(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame, int httpStatusCode) override;
        virtual void OnLoadError(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                                 ErrorCode errorCode, const CefString& errorText, const CefString& failedUrl) override;

        // CefDisplayHandler
        virtual void OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                           bool isLoading, bool canGoBack, bool canGoForward) override;

        // Accessors for CefWebBrowser to update viewport
        void setViewSize(int w, int h) { width_ = w; height_ = h; }
        int viewWidth() const { return width_; }
        int viewHeight() const { return height_; }
        bool hasPainted() const { return hasPainted_; }

    private:
        CefWebBrowser* owner_;
        BrowserPaintCallback paintCb_;
        int width_;
        int height_;
        bool hasPainted_ = false;
        bool routerReady_ = false;

        // Message router for JS bridge
        CefRefPtr<CefMessageRouterBrowserSide> messageRouter_;

        // Message router handler (note: raw ptr, cleaned up in OnBeforeClose)
        class JsBridgeHandler : public CefMessageRouterBrowserSide::Handler {
            JsRequestCallback cb_;
        public:
            explicit JsBridgeHandler(JsRequestCallback cb) : cb_(std::move(cb)) {}
            bool OnQuery(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                         int64_t, const CefString& request, bool,
                         CefRefPtr<Callback> callback) override;
            void OnQueryCanceled(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                                 int64_t) override {}
        };
        JsBridgeHandler* jsHandler_ = nullptr;

        // Popup state (for <select> dropdowns)
        bool popupShown_ = false;
        CefRect popupRect_;
        std::vector<uint8_t> popupPixels_;
        int popupPixelW_ = 0;
        int popupPixelH_ = 0;
        mutable std::mutex popupMutex_;

        IMPLEMENT_REFCOUNTING(ClientHandler);
    };

    CefRefPtr<CefBrowser> browser_;
    CefRefPtr<ClientHandler> clientHandler_;
    JsRequestCallback jsCallback_;
    PageReadyCallback pageReadyCb_;
#endif

    int width_ = 1280;
    int height_ = 800;
    bool closing_ = false;
    std::string pendingUrl_;
};

} // namespace flightmap
