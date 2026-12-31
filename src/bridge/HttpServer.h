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
#include <memory>
#include <thread>
#include <future>
#include <chrono>
#include <atomic>
#include <mutex>
#include <condition_variable>

namespace flightmap {

class JsBridge;
class MapCache;
class BriefingStore;
struct HttpWorkerPool;

/**
 * Minimal embedded HTTP server for JS↔C++ bridge.
 * Runs on localhost:15000, handles /api/* routes via JsBridge,
 * and serves static files from a web root directory.
 *
 * Used as fallback when CEF's cefQuery bridge is not reachable
 * (e.g., when running in X-Plane's shared CEF context).
 */
class HttpServer {
public:
    HttpServer();
    ~HttpServer();

    // Start server on background thread. Blocks until server is listening.
    bool start(int port, const std::string& webRoot, JsBridge* bridge);

    // Stop server and join thread.
    void stop();

    bool isRunning() const { return running_; }
    int port() const { return port_; }

private:
    void runLoop();

    std::string handleRequest(const std::string& method,
                               const std::string& path,
                               const std::string& body,
                               const std::string& mapHost = {});

    std::string loadStaticFile(const std::string& relPath);

    std::string buildHttpResponse(int code, const std::string& body,
                                   const std::string& contentType);

    std::thread thread_;
    std::future<std::string> sigJob_;
    std::string sigResult_;
    std::chrono::steady_clock::time_point sigNext_{};
    std::future<std::string> tafJob_;
    std::string tafIds_, tafResult_;
    std::chrono::steady_clock::time_point tafStarted_{};
    std::atomic<bool> running_{false};
    std::mutex startMutex_;
    std::condition_variable startCv_;
    bool ready_ = false;
    bool bindFailed_ = false;
    int port_ = 0;
    std::string webRoot_;
    JsBridge* bridge_ = nullptr;
    std::unique_ptr<MapCache> mapCache_;
    std::unique_ptr<BriefingStore> briefings_;
    // Updated only on the serial HTTP thread. A restart invalidates old clients.
    long long planRevision_ = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    std::string planPdf_;
    std::unique_ptr<HttpWorkerPool> workerPool_;
};

} // namespace flightmap
