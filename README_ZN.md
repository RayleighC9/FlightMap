# Rayleigh · FlightMap — X-Plane 12 航路规划、飞行简报与性能计算插件

<p align="center">
  <img src="res/webmap/css/logo.png" alt="FlightMap · Rayleigh" width="480">
</p>

[中文](README.md) | [English](README_EN.md)

基于 **X-Plane 12 官方 XPLM 4.4 SDK** 与原生 CEF 浏览器窗口的航图与飞行计划插件。  
提供本地导航数据航路规划、SID/STAR/进近程序选择、燃油与载重计划、LIDO 风格 RayleighBrief 飞行简报（OFP）、机场天气、起飞与着陆性能计算、机场详细地图与滑行路线规划、实时交通、跨设备同步以及多种格式导出。

由 **RayleighC9** 设计开发。

> 天气与计算结果仅供模拟飞行演示，性能估算可能不准确。

---

## 界面截图

### 飞行计划页（载重表 / 航路预览 / 高度剖面）

![飞行计划页](docs/pic/Overview.png)

### 选航路并比较时间与耗油

![建议航路列表](<docs/pic/Sugguest Route.png>)

### RayleighBrief 飞行简报（OFP）

![简报预览](docs/pic/Briefing.png)

### 航路图与高空风温图（UAD）

![航路图](docs/pic/Map1.png)

![高空风温图](docs/pic/Map2.png)

### 机场天气与跑道风分量

![机场天气](docs/pic/AirportWeather.png)

### 起飞性能计算

![起飞性能计算](docs/pic/TO.png)

### 着陆性能计算

![着陆性能计算](docs/pic/LAD.png)

### 机场地图与滑行路线（实时交通 / 高度剖面）

![滑行路线与实时交通](docs/pic/Map3.png)

### 飞行计划导出

![飞行计划导出](docs/pic/Export.png)

---

## 功能

### 航路规划

- **多候选航路**：自动规划会比较地面航路、结合高空风计算空中距离，并为推荐跑道匹配离场/进场程序；支持 eAIP 航路源与 FlightMap 本地航路。
- **手动调整**：可更换跑道、SID、STAR、进近程序及过渡点；复飞和备降航路跟随所选到达跑道。
- **导入航路**：支持粘贴 I1100 航路文本，或从 X-Plane `Output/FMS plans` 文件列表中选择计划。
- **备降机场**：留空时自动推荐备降机场（搜索范围 150/250/400 NM，结合天气、跑道、进近与 SIGMET 评分）；也可手动指定。
- **备降航线**：从主航路复飞程序出发，枚举备降机场全部进近，选择最短“复飞 + 进近”方案并以橙色虚线显示。
- **IATA / ICAO**：起降与备降机场支持 IATA 三字码自动转为 ICAO（如 PVG→ZSPD、TFU→ZUTF）。

### 时间、燃油与载重

- **燃油与载重计划**：覆盖 **34 种机型**（A318/A319/A320/A321/A19N/A20N/A21N/A332/A333/A338/A339/A342/A343/A345/A346/A359/A35K/A388/B737/B738/B739/B37M/B38M/B39M/B744/B748/B772/B77L/B77W/B788/B789/B78X/BCS1/BCS3 等），支持自动配载乘客与货邮。
- **成本指数与巡航优化**：可手填 CI，或根据计划轮挡时间反算；自动巡航规划考虑机型、重量、风与温度，并给出阶梯爬升建议（航程 ≥ 1200 NM）。
- **时间计算**：空中时间、轮挡时间（含滑出/滑入）、预计到达与剩余航程/剩余飞行时间；跨日到达显示 `(+1)`。
- **载重表**：ZFW/TOW/LW、最大允许业载、轮挡燃油与各燃油分项（航程、滑行、备用、备降、等待、额外等），超限警告。
- **Navlog 与风信息**：按航点/航段显示 AWY、FIX、FL（含 TOC/TOD）、航点风、风分量、温度偏差、累计已耗油/剩余油；WIND INFORMATION 按 CLIMB/TOC/航点/TOD/DESCENT 显示多高度层风向风速与实际温度。
- **实况高空风与 ISA**：解码 X-Plane 实时天气 GRIB2（`Output/real weather`）获取高空风与温度，沿航线采样计算平均风、风分量与 ISA 偏差。

### RayleighBrief 飞行简报（OFP）

- **本地生成 OFP**：按 LIDO 风格生成飞行简报，包含摘要、燃油、载重与时刻、主/备航路日志、风温、模拟 ATC FPL、起降分析（TLR）与气象报文。
- **Briefing Preview**：计划页内展开 **ATC Flight Plan**、**Briefing Preview** 与 **Flight Maps**；支持章节跳转、复制正文。
- **飞行图表（Flight Maps）**：航路图、SIG WX（SIGMET 与本地合成天气）、三张高空风温图（UAD，按巡航高度选层）、垂直剖面图（含地形/MORA/风羽）；支持轮播、触摸切换与缩放。
- **PDF 简报**：支持书签导航，可跳转至航路日志、起降分析与附图。
- **机模兼容**：本地生成 OFP XML/JSON；支持 ToLiss、Calibra A330-200、Zibo 等机模通过本地接口请求 OFP；Windows 下可通过 WinHTTP 拦截把 `simbrief.com` 请求重定向到本地插件（设置页可开关）。
- **按需生成与清理**：FMS、PDF 与图片按最近 10 个计划保留，XML 仅保留最新一份。

### 机场天气

- 优先读取模拟器本地天气（METAR/TAF），可联网补充 TAF 与 SIGMET（aviationweather.gov）。
- 跑道示意图显示风分量与跑道长度；稳定风以 `←` 表示顶风分量、`↓` 表示横风分量。
- 支持展开出发、到达与备降机场，查看计划天气并对照当前天气。

### 起飞与着陆性能计算

- **起飞性能**：自动选择襟翼和推力，计算 FLEX / 假设温度、V1/VR/V2、场长限重、单发与停止距离、改进爬升等；支持 OPT737、A320 系列、FF777 本地标定与通用估算。
- **着陆性能**：覆盖 40 个机型，支持襟翼、刹车、反推与 VREF 增量调整，显示 LDA、加系数距离、实际距离与距离余量。
- **OFP 集成**：生成简报时同步计算起降分析并写入 TLR 章节与对比表。

### 机场地图与滑行

- **滑行路线规划**：按行进顺序点击机位、滑行道和跑道即可高亮路线（机位→跑道 / 跑道→机位 / 机位→机位）；Route Preview 显示航段标签与剩余滑行距离。
- **动态效果**：滑行道高亮动画、等待位置标线闪烁、机位自动识别、转弯连接曲线、跑道贴图；飞机经过的路段逐步取消高亮。
- **机场详细地图**：由 X-Plane `apt.dat` / CIFP 数据生成，显示机坪、滑行道、跑道与停机位细节；支持在设置面板重新生成。
- **离线底图**：OpenFreeMap 矢量瓦片 + MapLibre GL JS，随包提供离线瓦片与样式，支持在设置中按区域下载更高缩放瓦片；缺少 WebGL 时自动降级。
- **离线矢量叠加**：机场、跑道、滑行道、跑道/滑行道/停机位标注等地块 GeoJSON 按网格分块按需加载，带 LRU 缓存。
- **实时交通**：读取 X-Plane TCAS 目标，显示其他飞机的呼号、机型、高度、地速、垂直速度、距离与地面状态，按机型匹配俯视剪影图标。
- **飞行历史轨迹**：每秒记录位置、高度、航向与地速，地图以绿色虚线绘制本次飞行轨迹；Beacon 灯开启时自动识别为新飞行并重置记录。
- **自定义飞机图标**：随航向旋转；地图提供“定位到航线 / 定位到飞机”控件。
- **地图控制**：全屏/还原、深色/浅色主题、中英文界面与手机/平板响应式布局。

### 导出与跨设备同步

- **Flight Plan Export**：支持 RayleighBrief OFP（PDF）、标准 XP12 FMS、无 SID/STAR 的 XP12 FMS 与 Zibo `b738x.xml`。
- **文件命名**：两种 FMS 使用同一文件名（如 `VHHHZBAD01.fms`），导出到 `Output/FMS plans/`。
- **计划历史**：`Edit Flight` 保留当前数据返回编辑，`New Flight` 清空当前输入与结果。
- **跨设备同步**：游戏内插件、本机浏览器与局域网设备共享计划输入、生成结果与编辑状态；手机/平板可使用主机缓存的地图底图。
- **设置面板**：中英文切换、HTTP 端口（默认 `15000`）、按国家/区域下载瓦片、重新生成机场详细地图、RayleighBrief 请求拦截开关等。

---

## 安装

将 `FlightMap/` 目录复制到：

```text
X-Plane 12/Resources/plugins/
```

要求 **X-Plane 12.4.4 及以上**（SDK 4.4.0r2）。窗口使用 X-Plane 12 自带的 CEF 浏览器内容类型渲染，无需额外部署 CEF 动态库；起降性能界面与加密数据库随插件 `res/` 目录一并部署。

插件入口：**Plugins → FlightMap → Show/Hide Map Window**

---

## 构建

**环境要求**：Visual Studio 2022 或 MinGW-w64、CMake 3.20+、X-Plane 12.4.4+；工具脚本需要 Node.js（部分数据生成还需要 Python 3.10+）。

X-Plane SDK 4.4.0r2 通过 Git 子模块链接到官方仓库 [X-Plane/xpsdk](https://github.com/X-Plane/xpsdk) 的 [`xpsdk_4.4.0-r2`](https://github.com/X-Plane/xpsdk/releases/tag/xpsdk_4.4.0-r2) 版本，克隆时自动获取：

```bash
# 克隆（含 SDK 子模块）
git clone --recurse-submodules https://github.com/RayleighC9/FlightMap.git

# 已克隆仓库时初始化/更新 SDK
git submodule update --init --recursive
```

构建：

```bash
# 一键构建
build.bat

# 或手动
cmake -B build_vs -G "Visual Studio 17 2022" -A x64 -DXPLM_SDK_DIR=SDK4.4.0r2
cmake --build build_vs --config Release
```

输出至 `FlightMap/win_x64/flightmap.xpl`（同时打包 `res/webmap/`、`res/performance/` 与运行时 `tools/`）。

---

## 工程数据与资源生成

插件运行时只读取随包数据，以下脚本用于从原始数据/本机 X-Plane 数据重新生成各资源：

| 资源 | 生成工具 | 输出 |
| --- | --- | --- |
| 离线矢量瓦片 | `tools/download_ofm_tiles.js`（插件设置面板也可调用） | `res/webmap/assets/tiles/{z}/{x}/{y}.pbf` |
| 机场/跑道/滑行道/机位 GeoJSON | `node tools/generate_aviation_geojson.js [apt.dat]` | `res/webmap/assets/geojson/` |
| GeoJSON 空间分块与清单 | `node --max-old-space-size=4096 tools/tile_geojson.js` | `res/webmap/assets/geojson/tiled*/`、`tiles_manifest.json` |
| 机型燃油/性能表（34 机型） | `python tools/export_aerox_fuel.py` | `res/webmap/assets/fuel/` |
| eAIP 航路目录 | `python tools/export_eaip_routes.py` | `res/webmap/assets/eaip-routes.json` |
| 实时交通机型图标 | `python tools/export_traffic_icons.py` | `res/webmap/assets/traffic_icons/` |
| 起降性能加密数据库 | `node src/performance/pack.cjs` | `src/performance/db/aircraft.dat`、`runways.dat` |
| 发动机/机型原始表 | `python src/performance/build_data.py` | `src/performance/data/*.js` |
| FF777 本机标定缓存（可选） | `node src/performance/build_ff777.cjs <模拟器B777目录>` | `src/performance/data/ff777.local.js`（仅本机使用，已忽略） |

说明：

- 燃油/性能导出使用 AeroX 0.11 数据与 `tools/aircraft_limits.json`、`tools/ci_profiles.json` 配置；需要将 AeroX 与 OPT_737 原始数据放入 `thirdparty/` 目录。
- `src/performance/pack.cjs` 生成 AES-256-GCM 加密数据库，密钥保存在 `src/performance/DataKey.h`；更换密钥后需重建数据库与插件。
- 局域网页端 `takeoff.html` / `takeoff.js` / `takeoff.css` 由 CMake 复制到 `res/webmap/takeoff/`，性能数据库复制到 `res/performance/`，不暴露在网页根目录。

---

## 项目结构

```
src/
├── core/        插件入口、生命周期、日志、天气查询、RayleighBrief 请求拦截
├── nav/         导航数据解析、程序航段与航路规划、FMS 导出、GRIB2 解码、J2K 解码
├── browser/     XPLM 4.4 原生浏览器窗口封装
├── bridge/      JS↔C++ 通信桥接、HTTP 服务器、简报存储、地图缓存、XML→JSON
└── performance/ 起降性能引擎、加密数据库（db/）、原始数据（data/）与本地回归测试
res/webmap/      前端航图页面（index.html + js/ + Leaflet/MapLibre + 离线矢量瓦片 + 燃油/交通/性能资源）
tools/           运行时与开发工具（瓦片/机场地图生成、燃油/eAIP/交通图标/性能数据导出）
test/            桌面与 Node 回归测试
SDK4.4.0r2/      X-Plane SDK 4.4.0r2（Git 子模块，指向官方 xpsdk_4.4.0-r2）
docs/            界面截图
```

---

## 架构说明

插件启动一个嵌入式 HTTP 服务器（默认 `127.0.0.1:15000`），SDK 4.4 的浏览器窗口（`xplm_WindowContentTypeBrowser`）通过同源 HTTP 加载前端页面和 API；也可在浏览器或局域网设备打开同一地址共享计划。主要接口：

- `/api/airport/<icao>` — 机场 CIFP 数据
- `/api/route`、`/api/route/resolve`、`/api/route/weather` — 航路生成、候选解析与航路风温
- `/api/alternate_route` — 复飞至备降机场的最短进近航线
- `/api/weather` — 地面/高空天气（支持高度与 GRIB2 高空风）
- `/api/traffic`、`/api/aircraft`、`/api/flight_history` — 实时交通、飞机位置与飞行历史
- `/api/plan/state`、`/api/plan/preview`、`/api/plan/status`、`/api/settings` — 多端共享计划与设置
- `/api/briefing/snapshot`、`/api/briefing/route`、`/api/briefing/weather` — 飞行简报数据与按需生成
- `/api/export_fms`、`/api/export_zibo`、`/api/export_rayleighbrief`、`/api/export_pdf` — 各格式导出
- `/api/rayleighbrief/ofp.xml`、`/api/rayleighbrief/ofp.json`、`/api/rayleighbrief/*` — 机模本地 OFP / XPN / PDF / 图片服务
- `/api/takeoff/`、`/api/landing/` — 起降性能计算
- `/api/data/taf`、`/api/data/isigmet` — 可选 TAF / SIGMET 查询（aviationweather.gov）
- `/api/fms_list`、`/api/fms_read` — 读取 `Output/FMS plans` 中的 `.fms` 文件
- `/api/tile_download`、`/api/generate_airport_geojson`、`/api/map_view`、`/api/mapcache` — 地图瓦片与机场地图资源

导出 `.fms` 时会移除 SID/STAR/APP 程序内部航点，保留起飞机场、首个直飞航点（DRCT）、航路点及到达机场，并在文件头写入 `SID`/`STAR` 程序名与 `DEPRWY`/`DESRWY`。

---

## 开源协议

本项目采用 **GNU General Public License v3.0 (GPL-3.0)** 开源，详见 [LICENSE](LICENSE)。

第三方组件与数据：
- **X-Plane SDK 4.4.0r2** — BSD 风格许可，版权归 Laminar Research / Sandy Barbour & Ben Supnik 所有
- **NCEPLIBS-g2c** — `src/nav/grib2/` 中的 GRIB2 解码代码改写自 NOAA-EMC 的开源项目 [NCEPLIBS-g2c](https://github.com/NOAA-EMC/NCEPLIBS-g2c) 的 C 语言实现，采用 LGPL-3.0 许可，原始版权声明与许可全文见 `src/nav/grib2/LICENSE.md`
- **OpenJPEG 2.5.4** — `src/nav/openjpeg/` 中的 JPEG 2000 解码器改写自 OpenJPEG，保留其 BSD-2-Clause 许可与声明（见 `src/nav/openjpeg/LICENSE.md`、`NOTICES.txt`）
- **AeroX 0.11** — 燃油与性能数据来源，LGPL-3.0 许可；**OPT_737** — 跑道与 737 速度表数据，MIT 许可
- **OpenFreeMap / OpenMapTiles / OpenStreetMap** — 离线矢量瓦片底图与样式，数据归 © OpenStreetMap contributors（ODbL）
- **Leaflet** / **Leaflet.VectorGrid** / **MapLibre GL JS** / **Leaflet.MapLibre** — BSD-2-Clause / ISC / BSD-3-Clause 许可
- **Natural Earth** — 公有领域（Public Domain）

> 本项目为模拟飞行辅助工具，性能与天气结果仅供模拟演示；FF777 本机标定缓存含机模数据，仅供本机使用，不随项目分发。
