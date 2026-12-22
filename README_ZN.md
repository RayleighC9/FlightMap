# Rayleigh · FlightMap — X-Plane 12 地图与 FMS 插件

<p align="center">
  <img src="res/webmap/css/logo.png" alt="FlightMap · Rayleigh" width="480">
</p>

[中文](README.md) | [English](README_EN.md)

基于 **X-Plane 12 官方 XPLM 4.4 SDK** 与原生 CEF 浏览器窗口的地图插件。  
提供机场数据查询、SID/STAR/进近程序选择、航路规划、出发时间与预计到达计算、燃油与载重计划、离线航路地图与机场详细地图，以及一键导出 `.fms` 文件功能。

由 **RayleighC9** 设计开发。

---

## 界面截图

### 主界面（深色 / 浅色）

| 深色主题 | 浅色主题 |
| --- | --- |
| ![深色主界面](docs/pic/main-dark-ZH.png) | ![浅色主界面](docs/pic/main-light-ZH.png) |

### 机场、天气选跑道与程序选择

![出发 SID](docs/pic/departure-sid-ZH.png)

### 航路点序列、航路文本与航段明细

![航路点与航段](docs/pic/waypoints-route-legs-ZH.png)

### 出发时间 / 预计到达

![出发时间与预计到达](docs/pic/departure-time-eta-ZH.png)

### 航路预览地图

![航路预览](docs/pic/route-map-ZH.png)

### 机场详细地图（跑道 / 滑行道 / 停机位）

![机场详细地图](docs/pic/airport-detailed-map.png)

### 滑行路线高亮

![滑行路线高亮](docs/pic/UPDATE.png)

### 燃油与载重计划（Beta）

![燃油与载重计划](docs/pic/PAYLOAD%20FUEL%20SETTING.png)

### Navlog 航段日志

![Navlog](docs/pic/NAV%20log.png)

### 高空风信息

![高空风信息](docs/pic/WIND%20information.png)

### 飞行历史轨迹

![飞行历史轨迹](docs/pic/HISTORY2.PNG)

### 完整界面（燃油计划 / 滑行路线 / 高度剖面）

![完整界面](docs/pic/HISTORY.PNG)

### I1100 航路导入与 FMS 文件读取

![I1100 导入](docs/pic/i1100-import-ZH.png)

### 设置面板

![设置](docs/pic/settings-ZH.png)

---

## 功能

- **机场与程序数据** — 跑道、SID/STAR/进近程序、过渡点，按跑道匹配程序列表；支持 IATA 三字码自动转为 ICAO（如 PVG→ZSPD、TFU→ZUTF）。
- **天气选跑道** — 通过 XPLM 4.4 天气 API 与 METAR 读取游戏内风向风速，显示顶风/顺风/侧风分量并自动推荐最佳跑道。
- **航路规划** — 将所选 SID/STAR/APP 展开为完整航点序列；中间段优先走航路，无航路时 DRCT 直飞；支持高/中低空航路、CIFP 跑道后缀 `B`，无 STAR 时自动选取最近航路点直飞到达机场。
- **出发时间 / 预计到达** — 输入出发时间或点击“当前时刻 / 同步模拟器”，结合巡航速度自动计算预计飞行时间、预计到达、基于实时飞机位置的剩余航程与剩余飞行时间。
- **燃油与载重计划（Beta）** — 支持 A19N/A20N/A21N/A332/A333/A342/A343/B738/B77W/B77L 等机型，输入乘客、行李货邮、成本指数 CI、滑行/APU 时间、额外燃油与备降时长，自动估算巡航高度、巡航 Mach/TAS、航程油/滑行油/备用油/备降油/等待油/轮挡油，以及 ZFW/TOW/LW/最大业载与超限警告。
- **Navlog 与高度剖面** — 按航点/航段显示 AWY、FIX、FL（含 TOC/TOD）、航点风、航段风分量、温度偏差、累计已耗油/剩余油；并绘制高度-距离垂直剖面图。
- **实况高空风与 ISA** — 解码 X-Plane 实时天气 GRIB2（`Output/real weather`）获取高空风与温度，沿航线采样计算平均风、风分量与 ISA 偏差，用于 ETA 与燃油计算。
- **高空风信息表（WIND INFORMATION）** — 按 CLIMB/TOC/航点/TOD/DESCENT 显示多个高度层的风向风速与实际温度，支持折叠/展开。
- **滑行路线高亮** — 在机场详细地图上点击滑行道/滑行道名/机位/跑道号规划滑行路线，白色高亮显示路径、总长度与机位引出线，出发跑道自动跟随航路。
- **飞行历史轨迹** — 每秒记录飞机位置、高度、航向与地速，地图以绿色虚线绘制本次飞行轨迹；Beacon 灯开启时自动识别为新飞行并重置记录。
- **航点与航段表** — 显示完整航点序列、经纬度、单段距离、累计距离，并提供单独的航段明细表。
- **航路文本** — 生成紧凑的 FMS 风格航路字符串，支持一键复制。
- **FMS 导出** — 一键导出 XP12 `.fms` 到 `Output/FMS plans`；剔除 SID/STAR/APP 内部航点，保留起降机场、首个直飞点、航路点和程序头。
- **FMS 文件读取** — 直接列出并读取 `Output/FMS plans` 下的 `.fms` 文件，导入后自动刷新航点表、航路文本、航段和地图。
- **I1100 导入** — 粘贴完整 I1100 航路文本，本地解析航点并导入。
- **离线航路地图** — Leaflet + 离线深色瓦片（全球 z1–z5，中国区域 z6–z10），支持按国家下载更高缩放瓦片及 `World_Dark_Gray_Reference` 标注层。
- **离线矢量叠加** — 机场、跑道、居民点、国界、道路、海岸线、水系、公园、建筑、滑行道、跑道/滑行道/停机位标注，GeoJSON 按网格分块按需加载。
- **机场详细地图** — 由 X-Plane `apt.dat` / CIFP 数据生成机场布局 GeoJSON，显示机坪、滑行道、跑道和停机位细节，支持在设置面板重新生成。
- **飞机实时位置** — 自定义飞机图标随航向旋转；地图提供“定位到航线 / 定位到飞机”控件。
- **深色 / 浅色主题** — 默认座舱深色主题，可切换白天模式并持久化保存。
- **中英文界面** — 设置面板内切换 English / 中文。
- **响应式布局** — 适配手机 / 平板（900px / 600px 断点），地图支持全屏。
- **自定义 HTTP 端口** — 内嵌 HTTP 服务器端口可配置（默认 `15000`）。

---

## 安装

将 `FlightMap/` 目录复制到：

```text
X-Plane 12/Resources/plugins/
```

---

## 构建

**环境要求**：Visual Studio 2022 或 MinGW-w64、CMake 3.20+、X-Plane 12.4.4+（SDK 4.4.0r2 需要 12.4.4 及以上）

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

输出至 `FlightMap/win_x64/flightmap.xpl`。

## 部署

将 `FlightMap/` 目录复制到 `X-Plane 12/Resources/plugins/`。

窗口使用 X-Plane 12.4.4 自带的 CEF 浏览器内容类型渲染，无需额外部署 CEF 动态库。

插件入口：**Plugins → FlightMap → Show/Hide Map Window**

---

## 地图资源

离线瓦片已下载至 `FlightMap/res/webmap/assets/tiles/`，格式为 `{z}/{x}/{y}.png`。
覆盖范围：全球 z1–z5、中国区域 (经度 73–135，纬度 18–54) z6–z10。

瓦片来源：ArcGIS World Dark Gray Base
(`https://server.arcgisonline.com/ArcGIS/rest/services/Canvas/World_Dark_Gray_Base/MapServer/tile/{z}/{y}/{x}`)。

重新下载/补齐瓦片：

```bash
bash tools/download_tiles.sh
```

按区域下载更高缩放级别（如城市/机场周边的 z11+ 道路街区细节）及同风格透明标注层 `World_Dark_Gray_Reference`：

```powershell
# 默认示例：北京区域 z11-z13（Base + Reference）
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1
# 自定义区域
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 -LonMin 120.8 -LonMax 122.2 -LatMin 30.6 -LatMax 31.8 -MinZoom 11 -MaxZoom 14
# 只下载底图
powershell -ExecutionPolicy Bypass -File tools\download_tiles.ps1 -BaseOnly
```

高缩放底图保存到 `assets/tiles/{z}/{x}/{y}.png`，标注叠加层保存到 `assets/tiles_ref/{z}/{x}/{y}.png`；前端会自动在 z10 底图之上叠加存在的细节瓦片和标注（缺失的瓦片透明，不影响显示）。

离线矢量叠加（机场/跑道/城市）：由 X-Plane `apt.dat` 生成到 `assets/geojson/`，地图会叠加跑道线、机场点和城市标注：

```bash
node tools/generate_aviation_geojson.js [path/to/apt.dat]
```

说明：离线瓦片到 z10 为止，主要提供区域底图与主干道路；街区级道路/建筑细节需要更高缩放级别（z11+）瓦片。GeoJSON 叠加层可提供机场/跑道/城市等矢量要素，不受瓦片缩放限制。

可选的第三方 GeoJSON（道路/居民点/国界，Natural Earth 数据）可用以下脚本下载并裁剪到亚洲区域，放入 `assets/geojson/` 后前端自动叠加；如有 OSM 等来源的矢量数据，也可直接命名 `roads.geojson` / `buildings.geojson` 放入同目录：

```powershell
powershell -ExecutionPolicy Bypass -File tools\download_geojson.ps1
```

需要下载的文件（来源仓库 `PrinsFrank/natural-earth-vector-geojson-only` 的 `geojson/` 目录）：

| 下载文件 | 保存为 |
| --- | --- |
| `ne_10m_roads.geojson` | `assets/geojson/roads.geojson` |
| `ne_10m_populated_places.geojson` | `assets/geojson/populated_places.geojson` |
| `ne_10m_admin_0_boundary_lines_land.geojson` | `assets/geojson/borders.geojson` |

以上文件已下载并裁剪到亚洲区域放入 `res/webmap/assets/geojson/`。脚本会自动裁剪到亚洲区域；如果手工下载，也可直接用 `node tools/filter_geojson.js <输入> <输出>` 裁剪。`bash tools/download_geojson.sh` 仍可用于 Bash 环境。

燃油与载重计划的机型性能表位于 `res/webmap/assets/fuel/`，由开发工具 `tools/export_aerox_fuel.py` 生成。

---

## 项目结构

```
src/
├── core/      插件入口、生命周期、日志、天气查询桥接
├── nav/       导航数据解析、程序航段与航路规划、FMS 导出、GRIB2 解码（grib2/ 改写自 NCEPLIBS-g2c）
├── browser/   XPLM 4.4 原生浏览器窗口封装
└── bridge/    JS↔C++ 通信桥接、嵌入式 HTTP 服务器
res/webmap/    前端航图页面 (index.html + navApi.js + Leaflet + 离线瓦片 + 燃油数据)
tools/         离线瓦片下载、GeoJSON/机场地图生成脚本
test/          桌面测试程序
SDK4.4.0r2/    X-Plane SDK 4.4.0r2（Git 子模块，指向官方 xpsdk_4.4.0-r2）
docs/          界面截图
```

---

## 架构说明

插件启动一个嵌入式 HTTP 服务器 (127.0.0.1:15000)，SDK 4.4 的浏览器窗口（`xplm_WindowContentTypeBrowser`）通过同源 HTTP 加载前端页面和 API：
- `/api/airport/<icao>` — 机场 CIFP 数据
- `/api/route` — 生成含 SID/STAR/APP 航点的完整航路
- `/api/weather` — 读取游戏内某坐标风向风速（支持高度与 GRIB2 高空风）
- `/api/export_fms` — 导出 .fms 文件
- `/api/fms_list` / `/api/fms_read` — 列出并读取 `Output/FMS plans` 中的 .fms 文件
- `/api/aircraft` — 实时飞机位置与飞行时间
- `/api/flight_history` — 本次飞行的历史轨迹
- `/api/settings` — 共享设置参数
- `/api/tile_download` — 按国家/区域下载离线瓦片
- `/api/generate_airport_geojson` — 重新生成机场详细地图

导出 .fms 时会移除 SID/STAR/APP 程序内部航点，保留起飞机场、第一个直飞航点（DRCT）、航路点及到达机场，并在文件头写入 `SID`/`STAR` 程序名。

---

## 开源协议

本项目采用 **GNU General Public License v3.0 (GPL-3.0)** 开源，详见 [LICENSE](LICENSE)。

第三方组件与数据：
- **X-Plane SDK 4.4.0r2** — BSD 风格许可，版权归 Laminar Research / Sandy Barbour & Ben Supnik 所有
- **NCEPLIBS-g2c** — `src/nav/grib2/` 中的 GRIB2 解码代码改写自 NOAA-EMC 的开源项目 [NCEPLIBS-g2c](https://github.com/NOAA-EMC/NCEPLIBS-g2c) 的 C 语言实现，采用 LGPL-3.0 许可（与 GPL-3.0 兼容），原始版权声明与许可全文见 `src/nav/grib2/LICENSE.md`
- **Leaflet** / **Leaflet.VectorGrid** — BSD-2-Clause / ISC 许可
- **Natural Earth** — 公有领域（Public Domain）
- 离线瓦片来源为 ArcGIS World Dark Gray Base，归 Esri 及数据提供方所有，仅用于个人学习用途
