/**
 * @file navApi.js
 * @brief 前端 API 兼容层 — 封装 CEF 原生桥接，接口与原 Flask fetch API 完全一致
 *
 * 使用方法：
 *   1. 在 index.html 中通过 <script src="js/navApi.js"></script> 引入
 *   2. 全局替换所有 fetch('/api/xxx') 为 window.navApi.xxx()
 *   3. 业务逻辑代码零修改
 *
 * 降级策略：
 *   - CEF 环境（window.cefQuery 存在）→ 使用原生桥接
 *   - 桌面浏览器（无 cefQuery）→ 自动回退到 HTTP 模式
 */

(function() {
    'use strict';

    // ========== 配置 ==========
    // Use global override if set (by C++ plugin), otherwise default
    const API_BASE = (typeof window._fmApiBase !== 'undefined')
        ? window._fmApiBase
        : 'http://localhost:5000/api';

    // ========== 检测运行环境 ==========
    // Allow C++ to force HTTP mode via window._fmForceHttp
    const forceHttp = (typeof window._fmForceHttp !== 'undefined' && window._fmForceHttp);
    const isCEF = !forceHttp && (typeof window.cefQuery !== 'undefined');
    const isDesktop = !isCEF;

    console.log('[navApi] Mode: isCEF=' + isCEF + ' forceHttp=' + forceHttp + ' API_BASE=' + API_BASE);

    // ========== CEF 桥接调用封装 ==========
    function cefCall(action, params) {
        return new Promise(function(resolve, reject) {
            if (!isCEF) {
                reject(new Error('CEF not available'));
                return;
            }

            var request = JSON.stringify({
                action: action,
                params: params || {}
            });

            window.cefQuery({
                request: request,
                onSuccess: function(response) {
                    try {
                        var data = JSON.parse(response);
                        resolve(data);
                    } catch (e) {
                        reject(new Error('Invalid JSON response: ' + e.message));
                    }
                },
                onFailure: function(err, msg) {
                    reject(new Error('CEF call failed: ' + (msg || err)));
                }
            });
        });
    }

    // ========== HTTP 回退调用封装 ==========
    function httpCall(url, method, body) {
        var opts = {
            method: method || 'GET',
            headers: { 'Content-Type': 'application/json' }
        };
        if (body) opts.body = JSON.stringify(body);
        return fetch(url, opts).then(function(response) {
            if (!response.ok) {
                return response.json().then(function(err) {
                    throw new Error(err.error || 'HTTP ' + response.status);
                }).catch(function(e) {
                    if (e instanceof SyntaxError) {
                        throw new Error('HTTP ' + response.status);
                    }
                    throw e;
                });
            }
            return response.json();
        });
    }

    // ========== API 接口 ==========
    //
    // 接口清单（与 Flask 路由一一对应）：
    //
    //   getAirport(icao)   → /api/airport/<icao>
    //   findRoute(params)  → /api/route
    //   exportFms(params)  → /api/export_fms
    //   getCycle()         → 导航周期
    //

    window.navApi = {
        /**
         * 获取机场 CIFP 数据
         * @param {string} icao ICAO 代码（如 "ZBAA"）
         * @returns {Promise<Object>} 机场数据（runways, sids, stars, approaches 等）
         *
         * 对齐 Flask: GET /api/airport/<icao>
         */
        getAirport: function(icao) {
            if (!icao || icao.length !== 4) {
                return Promise.reject(new Error('无效的 ICAO 代码'));
            }
            icao = icao.toUpperCase();

            if (isCEF) {
                return cefCall('getAirport', { icao: icao }).then(function(resp) {
                    if (resp.success) return resp.data;
                    throw new Error(resp.error || 'Airport not found');
                });
            } else {
                return httpCall(API_BASE + '/airport/' + icao).then(function(resp) {
                    if (resp.success) return resp.data;
                    throw new Error(resp.error || 'Airport not found');
                });
            }
        },

        /**
         * 构建完整航路
         * @param {Object} params 航路参数
         * @param {string} params.dep 起飞机场 ICAO
         * @param {string} params.arr 到达机场 ICAO
         * @param {string} [params.sid='DEFAULT'] SID 程序
         * @param {string} [params.star='DEFAULT'] STAR 程序
         * @param {string} [params.rwy_dep='default'] 出发跑道
         * @param {string} [params.rwy_arr='default'] 到达跑道
         * @param {string} [params.app=''] 进近程序
         * @param {string} [params.app_trans=''] 进近过渡
         * @returns {Promise<{waypoints: Array}>} 航路点数组
         *
         * 对齐 Flask: GET /api/route?dep=...&arr=...&sid=...&star=...&rwy_dep=...&rwy_arr=...
         */
        findRoute: function(params) {
            if (isCEF) {
                return cefCall('findRoute', params).then(function(resp) {
                    if (resp.success) return resp;
                    throw new Error(resp.error || 'Route generation failed');
                });
            } else {
                var url = API_BASE + '/route?dep=' + encodeURIComponent(params.dep || '') +
                          '&arr=' + encodeURIComponent(params.arr || '') +
                          '&sid=' + encodeURIComponent(params.sid || 'DEFAULT') +
                          '&star=' + encodeURIComponent(params.star || 'DEFAULT') +
                          '&rwy_dep=' + encodeURIComponent(params.rwy_dep || 'default') +
                          '&rwy_arr=' + encodeURIComponent(params.rwy_arr || 'default') +
                          '&route_type=' + encodeURIComponent(params.route_type || '');
                if (params.alternatives === '1') url += '&alternatives=1';
                if (params.app) url += '&app=' + encodeURIComponent(params.app);
                if (params.app_trans) url += '&app_trans=' + encodeURIComponent(params.app_trans);
                return httpCall(url).then(function(resp) {
                    if (resp.waypoints) return resp;
                    throw new Error(resp.error || 'Route generation failed');
                });
            }
        },

        /**
         * 导出 FMS 文件
         * @param {Object} params 导出参数
         * @param {Array} params.waypoints 航路点数组
         * @param {string} params.dep 起飞机场
         * @param {string} params.arr 到达机场
         * @param {string} [params.cycle] 导航周期
         * @returns {Promise<{success: boolean, path?: string}>}
         *
         * 对齐 Flask: POST /api/export_fms
         */
        exportFms: function(params) {
            if (isCEF) {
                return cefCall('exportFms', params).then(function(resp) {
                    if (resp.success) return resp;
                    throw new Error(resp.error || 'Export failed');
                });
            } else {
                return httpCall(API_BASE + '/export_fms', 'POST', params).then(function(resp) {
                    if (resp.success) return resp;
                    throw new Error(resp.error || 'Export failed');
                });
            }
        },

        /**
         * 获取导航周期
         * @returns {Promise<string>} 导航周期（如 "2606"）
         */
        getCycle: function() {
            if (isCEF) {
                return cefCall('getCycle', {}).then(function(resp) {
                    if (resp.success) return resp.cycle;
                    throw new Error(resp.error || 'Failed to get cycle');
                });
            } else {
                return Promise.resolve('2606');
            }
        }
    };

    /**
     * 飞机位置更新回调（由原生 C++ 层调用）
     * 格式: window.onAircraftPosition(lat, lon, heading, speed, altitude)
     *
     * 前端监听此事件更新地图上的飞机图标
     */
    window.onAircraftPosition = function(lat, lon, heading, speed, altitude) {
        // 页面可覆盖此函数实现自定义处理
        var event = new CustomEvent('aircraftPosition', {
            detail: { lat: lat, lon: lon, heading: heading, speed: speed, altitude: altitude }
        });
        window.dispatchEvent(event);
    };

    console.log('[navApi] 初始化完成');
})();
