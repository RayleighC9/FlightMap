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

#include "browser/CefWebBrowser.h"
#include "core/Log.h"

#include <cstring>
#include <thread>

#ifdef CEF_AVAILABLE
#include "include/cef_app.h"
#include "include/cef_task.h"
#include "include/internal/cef_ptr.h"
#endif

namespace flightmap {

CefWebBrowser::CefWebBrowser() = default;

CefWebBrowser::~CefWebBrowser() {
    close();
}

bool CefWebBrowser::create(const std::string& url, int width, int height,
                         BrowserPaintCallback paintCb) {
#ifdef CEF_AVAILABLE
    width_ = width;
    height_ = height;
    pendingUrl_ = url;

    auto tid = std::this_thread::get_id();
    FM_LOG("CEF: Creating browser... %s (%dx%d) [thread=%zu]",
        url.c_str(), width, height,
        static_cast<size_t>(std::hash<std::thread::id>{}(tid)));

    // Log CEF thread info
    FM_LOG("CEF: CefCurrentlyOn(TID_UI)=%d TID_IO=%d",
        CefCurrentlyOn(TID_UI), CefCurrentlyOn(TID_IO));

    // Create client handler with explicit viewport size
    clientHandler_ = new ClientHandler(this, paintCb, width, height);

    // Set up JS message router BEFORE creating browser.
    // The router must exist before the browser to intercept queries from
    // X-Plane's renderer-side cefQuery injection.
    if (jsCallback_) {
        CefMessageRouterConfig config;
        config.js_query_function = "cefQuery";
        config.js_cancel_function = "cefQueryCancel";
        clientHandler_->messageRouter_ = CefMessageRouterBrowserSide::Create(config);

        clientHandler_->jsHandler_ = new ClientHandler::JsBridgeHandler(jsCallback_);
        clientHandler_->messageRouter_->AddHandler(clientHandler_->jsHandler_, false);
        clientHandler_->routerReady_ = true;
        FM_LOG("CEF: Message router set up (before browser creation)");
    }

    // Window info for OSR
    CefWindowInfo windowInfo;
    windowInfo.SetAsWindowless(nullptr);  // OSR mode (no parent window)

    // CRITICAL: Disable shared texture (GPU compositing) to force software
    // rendering path. In shared texture mode, CEF sends frames via
    // OnAcceleratedPaint instead of OnPaint, and our app only implements
    // OnPaint. X-Plane's CEF configuration may default to shared textures,
    // which would cause OnPaint to NEVER fire and produce a blank page.
    windowInfo.shared_texture_enabled = FALSE;

    // Browser settings
    CefBrowserSettings browserSettings;
    browserSettings.windowless_frame_rate = 30;
    browserSettings.javascript = STATE_ENABLED;

    // Create browser synchronously
    browser_ = CefBrowserHost::CreateBrowserSync(
        windowInfo, clientHandler_.get(), url, browserSettings,
        nullptr, nullptr);

    if (!browser_) {
        FM_LOG("CEF: FAILED to create browser!");
        clientHandler_ = nullptr;
        return false;
    }

    FM_LOG("CEF: Browser created successfully (ptr=%p)", browser_.get());

    // Check main frame
    CefRefPtr<CefFrame> mainFrame = browser_->GetMainFrame();
    if (mainFrame) {
        FM_LOG("CEF: Main frame valid, identifier=%lld",
            (long long)mainFrame->GetIdentifier());
    } else {
        FM_LOG("CEF: WARNING - No main frame available after create!");
    }

    FM_LOG("CEF: Browser host ready");

    return true;
#else
    (void)url; (void)width; (void)height; (void)paintCb;
    FM_LOG("CEF: Not available (recompile with CEF)");
    return false;
#endif
}

void CefWebBrowser::loadUrl(const std::string& url) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
        if (frame) {
            FM_LOG("CEF: loadUrl %s", url.c_str());
            frame->LoadURL(url);
        } else {
            FM_LOG("CEF: loadUrl failed - no main frame");
        }
    }
#else
    (void)url;
#endif
}

void CefWebBrowser::resize(int width, int height) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        width_ = width;
        height_ = height;
        if (clientHandler_) {
            clientHandler_->setViewSize(width, height);
        }
        // WasResized should be called from the CEF UI thread.
        // If not on UI thread, CEF will queue it internally.
        browser_->GetHost()->WasResized();
    }
#else
    (void)width; (void)height;
#endif
}

void CefWebBrowser::sendMouseMove(int x, int y) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefMouseEvent ev;
        ev.x = x;
        ev.y = y;
        browser_->GetHost()->SendMouseMoveEvent(ev, false);
    }
#else
    (void)x; (void)y;
#endif
}

void CefWebBrowser::sendMouseClick(int x, int y, int button, bool down, int clicks) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefMouseEvent ev;
        ev.x = x;
        ev.y = y;
        CefBrowserHost::MouseButtonType btn = CefBrowserHost::MouseButtonType::MBT_LEFT;
        if (button == 1) btn = CefBrowserHost::MouseButtonType::MBT_MIDDLE;
        else if (button == 2) btn = CefBrowserHost::MouseButtonType::MBT_RIGHT;
        browser_->GetHost()->SendMouseClickEvent(ev, btn, !down, clicks);
    }
#else
    (void)x; (void)y; (void)button; (void)down; (void)clicks;
#endif
}

void CefWebBrowser::sendMouseWheel(int x, int y, int deltaX, int deltaY) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefMouseEvent ev;
        ev.x = x;
        ev.y = y;
        browser_->GetHost()->SendMouseWheelEvent(ev, deltaX, deltaY);
    }
#else
    (void)x; (void)y; (void)deltaX; (void)deltaY;
#endif
}

void CefWebBrowser::sendKeyPress(int keyCode, bool down) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefKeyEvent ev;
        ev.type = down ? KEYEVENT_RAWKEYDOWN : KEYEVENT_KEYUP;
        ev.windows_key_code = keyCode;
        ev.native_key_code = keyCode;
        ev.is_system_key = false;
        browser_->GetHost()->SendKeyEvent(ev);
    }
#else
    (void)keyCode; (void)down;
#endif
}

void CefWebBrowser::executeJavaScript(const std::string& code) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
        if (frame) {
            frame->ExecuteJavaScript(code, frame->GetURL(), 0);
        }
    }
#else
    (void)code;
#endif
}

void CefWebBrowser::setFocus(bool focus) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        browser_->GetHost()->SetFocus(focus);
    }
#else
    (void)focus;
#endif
}

void CefWebBrowser::sendChar(char c) {
#ifdef CEF_AVAILABLE
    if (browser_) {
        CefKeyEvent ev;
        ev.type = KEYEVENT_CHAR;
        ev.windows_key_code = c;
        ev.native_key_code = c;
        ev.character = c;
        ev.is_system_key = false;
        browser_->GetHost()->SendKeyEvent(ev);
    }
#else
    (void)c;
#endif
}

void CefWebBrowser::close() {
#ifdef CEF_AVAILABLE
    if (browser_) {
        FM_LOG("CEF: Closing browser...");
        browser_->GetHost()->CloseBrowser(true);
        browser_ = nullptr;
        clientHandler_ = nullptr;
        FM_LOG("CEF: Browser closed");
    }
#endif
    closing_ = true;
}

bool CefWebBrowser::isLoading() const {
#ifdef CEF_AVAILABLE
    return browser_ ? browser_->IsLoading() : false;
#else
    return false;
#endif
}

void CefWebBrowser::pumpMessageLoop() {
#ifdef CEF_AVAILABLE
    CefDoMessageLoopWork();
#endif
}

bool CefWebBrowser::hasPopup() const {
#ifdef CEF_AVAILABLE
    if (clientHandler_) return clientHandler_->popupShown_;
#endif
    return false;
}

CefWebBrowser::PopupData CefWebBrowser::getPopupData() const {
    PopupData d = {};
#ifdef CEF_AVAILABLE
    if (clientHandler_) {
        std::lock_guard<std::mutex> lock(clientHandler_->popupMutex_);
        d.x = clientHandler_->popupRect_.x;
        d.y = clientHandler_->popupRect_.y;
        d.w = clientHandler_->popupRect_.width;
        d.h = clientHandler_->popupRect_.height;
        d.pixels = &clientHandler_->popupPixels_;
    }
#endif
    return d;
}

void CefWebBrowser::diagnose() {
#ifdef CEF_AVAILABLE
    FM_LOG("CEF DIAGNOSE: browser=%p created=%d loading=%d closing=%d",
        browser_.get(), isCreated(), isLoading(), closing_);
    if (clientHandler_) {
        FM_LOG("CEF DIAGNOSE: view=%dx%d hasPainted=%d",
            clientHandler_->viewWidth(), clientHandler_->viewHeight(),
            clientHandler_->hasPainted());
    }
    if (browser_) {
        FM_LOG("CEF DIAGNOSE: browser->CanGoBack=%d CanGoForward=%d IsLoading=%d",
            browser_->CanGoBack(), browser_->CanGoForward(), browser_->IsLoading());
        CefRefPtr<CefFrame> mainFrame = browser_->GetMainFrame();
        if (mainFrame) {
            FM_LOG("CEF DIAGNOSE: frame url=%s valid=%d",
                mainFrame->GetURL().ToString().c_str(), mainFrame->IsValid());
        }
    }
    FM_LOG("CEF DIAGNOSE: CefCurrentlyOn(TID_UI)=%d TID_IO=%d",
        CefCurrentlyOn(TID_UI), CefCurrentlyOn(TID_IO));
#endif
}

// ========== ClientHandler Implementation ==========

#ifdef CEF_AVAILABLE

CefWebBrowser::ClientHandler::ClientHandler(CefWebBrowser* owner, BrowserPaintCallback cb,
                                            int initialWidth, int initialHeight)
    : owner_(owner), paintCb_(cb), width_(initialWidth), height_(initialHeight) {
    FM_LOG("CEF: ClientHandler created, viewport=%dx%d", width_, height_);
}

void CefWebBrowser::ClientHandler::GetViewRect(CefRefPtr<CefBrowser> browser, CefRect& rect) {
    rect.x = 0;
    rect.y = 0;
    rect.width = width_;
    rect.height = height_;
    static bool firstGetViewRect = true;
    if (firstGetViewRect) {
        FM_LOG("CEF: GetViewRect called, returning %dx%d", width_, height_);
        firstGetViewRect = false;
    }
}

void CefWebBrowser::ClientHandler::OnPaint(CefRefPtr<CefBrowser> browser, PaintElementType type,
                                         const RectList& dirtyRects, const void* buffer,
                                         int width, int height) {
    if (type == PET_POPUP) {
        // Store popup pixels for compositing by the renderer
        std::lock_guard<std::mutex> lock(popupMutex_);
        popupPixelW_ = width;
        popupPixelH_ = height;
        size_t sz = static_cast<size_t>(width) * height * 4;
        popupPixels_.resize(sz);
        std::memcpy(popupPixels_.data(), buffer, sz);
        return;
    }

    // PET_VIEW - main content
    if (!hasPainted_) {
        hasPainted_ = true;
        FM_LOG("CEF: FIRST OnPaint! type=%d size=%dx%d buffer=%p",
            type, width, height, buffer);
    }
    if (paintCb_) {
        paintCb_(static_cast<const uint8_t*>(buffer), width, height);
    }
    if (width != width_ || height != height_) {
        width_ = width;
        height_ = height;
    }
}

void CefWebBrowser::ClientHandler::OnAcceleratedPaint(CefRefPtr<CefBrowser> browser,
                                                        PaintElementType type,
                                                        const RectList& dirtyRects,
                                                        void* shared_handle) {
    // If this fires but OnPaint never fires, X-Plane uses GPU shared textures
    // and windowInfo.shared_texture_enabled = FALSE must be set.
    static bool warned = false;
    if (!warned) {
        FM_LOG("CEF: WARNING - OnAcceleratedPaint called (type=%d handle=%p)",
            type, shared_handle);
        FM_LOG("CEF: shared_texture_enabled=TRUE - OnPaint will NOT fire!");
        warned = true;
    }
}

void CefWebBrowser::ClientHandler::OnPopupShow(CefRefPtr<CefBrowser> browser, bool show) {
    std::lock_guard<std::mutex> lock(popupMutex_);
    popupShown_ = show;
    if (!show) {
        popupPixels_.clear();
        popupPixelW_ = 0;
        popupPixelH_ = 0;
    }
    FM_LOG("CEF: OnPopupShow show=%d", show);
}

void CefWebBrowser::ClientHandler::OnPopupSize(CefRefPtr<CefBrowser> browser, const CefRect& rect) {
    std::lock_guard<std::mutex> lock(popupMutex_);
    popupRect_ = rect;
    FM_LOG("CEF: OnPopupSize rect=%d,%d %dx%d", rect.x, rect.y, rect.width, rect.height);
}

void CefWebBrowser::ClientHandler::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
    FM_LOG("CEF: OnAfterCreated - browser=%p router=%p handler=%p",
        browser.get(), messageRouter_.get(), jsHandler_);
}

// JsBridgeHandler::OnQuery implementation
bool CefWebBrowser::ClientHandler::JsBridgeHandler::OnQuery(
    CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
    int64_t queryId, const CefString& request, bool,
    CefRefPtr<Callback> callback) {
    std::string reqStr = request.ToString();
    FM_LOG("JsBridge OnQuery id=%lld req=%s", (long long)queryId, reqStr.c_str());
    std::string result = cb_(reqStr);
    FM_LOG("JsBridge result=%s", result.c_str());
    callback->Success(result);
    return true;
}

bool CefWebBrowser::ClientHandler::DoClose(CefRefPtr<CefBrowser> browser) {
    FM_LOG("CEF: DoClose");
    return false;
}

void CefWebBrowser::ClientHandler::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
    FM_LOG("CEF: OnBeforeClose");
    if (messageRouter_) {
        messageRouter_->RemoveHandler(jsHandler_);
        delete jsHandler_;
        jsHandler_ = nullptr;
        messageRouter_ = nullptr;
    }
    if (owner_) owner_->browser_ = nullptr;
}

void CefWebBrowser::ClientHandler::OnLoadStart(CefRefPtr<CefBrowser> browser,
                                                 CefRefPtr<CefFrame> frame,
                                                 TransitionType transitionType) {
    FM_LOG("CEF: OnLoadStart url=%s main=%d",
        frame->GetURL().ToString().c_str(), frame->IsMain());
}

void CefWebBrowser::ClientHandler::OnLoadEnd(CefRefPtr<CefBrowser> browser,
                                              CefRefPtr<CefFrame> frame, int httpStatusCode) {
    FM_LOG("CEF: OnLoadEnd url=%s status=%d main=%d",
        frame->GetURL().ToString().c_str(), httpStatusCode, frame->IsMain());
    // Fire page-ready callback on main frame load
    if (frame->IsMain() && owner_ && owner_->pageReadyCb_) {
        owner_->pageReadyCb_();
    }
}

void CefWebBrowser::ClientHandler::OnLoadError(CefRefPtr<CefBrowser> browser,
                                                CefRefPtr<CefFrame> frame,
                                                ErrorCode errorCode,
                                                const CefString& errorText,
                                                const CefString& failedUrl) {
    std::string err = errorText.ToString();
    std::string url = failedUrl.ToString();
    FM_LOG("CEF: LOAD ERROR code=%d text=\"%s\" url=\"%s\"",
        errorCode, err.c_str(), url.c_str());
}

void CefWebBrowser::ClientHandler::OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                                         bool isLoading,
                                                         bool canGoBack,
                                                         bool canGoForward) {
    FM_LOG("CEF: OnLoadingStateChange isLoading=%d canGoBack=%d canGoForward=%d",
        isLoading, canGoBack, canGoForward);
}

#endif // CEF_AVAILABLE

} // namespace flightmap
