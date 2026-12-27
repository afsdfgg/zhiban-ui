# ZhibanOS Kids Edition — 智伴 1X（GS705B）儿童全能 AI 学习机 & 卡通桌面系统

> 基于博主「李明殊」开源作品 **[howill-tech/zhiban-ui](https://github.com/howill-tech/zhiban-ui)** 与 `xiaozhi-zhiban` 深度二次重构。  
> 让吃灰停服的智伴 1X 机器人彻底告别原厂停服桌面与 74 秒重启，变身为 **3~8 岁儿童专属 3D 卡通 AI 学习机**，全程运行于 56 MB 内存（实测开机可用内存仍余 `23 MB+`），支持无损备份与一键还原。

[![Release](https://img.shields.io/github/v/release/zhaoboy9692/zhiban-ui?label=完整刷机包下载&color=29B6F6)](https://github.com/zhaoboy9692/zhiban-ui/releases/latest)
[![Platform](https://img.shields.io/badge/硬件平台-智伴1X%20(GS705B%20ATS3605)-00B8D4)](#硬件与底层修复)
[![Memory](https://img.shields.io/badge/运行内存-56MB%20RAM%20(余23MB+)-4CAF50)](#硬件与底层修复)

---

## 一、界面实机渲染预览（800×480）

### 1. 男宝蓝天 / 女宝粉甜 · 100% 全站双套卡通皮肤
| 男宝蓝天首页（影音 / 学习 / 游戏等 6 大入口） | 女宝粉甜首页（彩虹云朵小兔公主） |
| :---: | :---: |
| ![男宝首页](docs/screenshots/01_home_boy.png) | ![女宝首页](docs/screenshots/02_home_girl.png) |

### 2. 影音中心：音乐源（热门 / 发现 / 推荐）+ TF 储存卡
> 首页 6 大入口之一是「影音 · 音乐 · 储存卡」：
> - **音乐**卡进入播放器，三个页签 **热门 / 发现 / 推荐** 的内容都从「音乐源」读取：热门=热歌榜、发现=本地歌单与搜索、推荐=飙升榜（右上「助眠」进入白噪音面板）。列表底部是迷你播放条（上一首 / 播放暂停 / 下一首 / 音量 / 动效），点歌名区进全屏歌词可视化。
> - **音乐源**（右上「音乐源」出二维码）：手机扫码打开 `http://<设备IP>:9002/music`，填 **桥地址** + **LX 音源脚本链接**（如 `https://lx-ms.pages.dev/src/allinone/latest.js`），设备把音源交给电脑/NAS 上的 `tools/music_hub.mjs` 执行取链，再把音频流回传设备缓冲播放；小智也能语音点歌。
> - **储存卡**卡直接打开 TF 卡文件管理（浏览 / 打开 / 删除，音乐、绘本、图片、视频同一入口）。
> - 原宠物养成模块（喂食 / 洗澡 / 装扮 / 等级 / 悬浮宠物）已整体移除。

| 男宝蓝天 · 影音中心（音乐 / 储存卡） | 女宝粉甜 · 影音中心 |
| :---: | :---: |
| ![影音中心男宝](docs/screenshots/23_av_boy.png) | ![影音中心女宝](docs/screenshots/24_av_girl.png) |

| 热门（音乐源热歌榜 + 迷你播放条） | 推荐（飙升榜，右上「助眠」切白噪音） |
| :---: | :---: |
| ![热门](docs/screenshots/25_music_hot_boy.png) | ![推荐](docs/screenshots/26_music_recommend_boy.png) |

| 发现（本地歌单） | 音乐源二维码（手机填桥地址 + 音源链接） |
| :---: | :---: |
| ![发现](docs/screenshots/27_music_discover_boy.png) | ![音乐源](docs/screenshots/28_music_source_qr.png) |

### 3. 全能学习乐园（识字 / 凑十法数学 / 古诗接龙 / 绘本 / 英语 / 学习报告）
| 4×2 八大入口学习乐园 + 今日打卡 | 趣味识字（120 核心汉字米字格 + 听音选字） |
| :---: | :---: |
| ![学习乐园](docs/screenshots/09_learn_hub.png) | ![趣味识字](docs/screenshots/10_study_hanzi.png) |

| 趣味数学（10 以内点数 + 20 以内凑十法图解） | 古诗跟背与接龙（36 首必背古诗，女宝粉甜皮肤） |
| :---: | :---: |
| ![趣味数学凑十法](docs/screenshots/11_study_math_ten.png) | ![古诗接龙](docs/screenshots/12_study_poem_girl.png) |

### 4. 游戏岛防沉迷 + 固定 8 萌名语音唤醒 + 卡通 Wi-Fi + 真二维码工作台 + 双色萌眼屏保
| 游戏岛（6 款内置儿童游戏 + 经典/体感） | 游戏岛护眼防沉迷弹窗 + 家长算术解锁 |
| :---: | :---: |
| ![游戏岛](docs/screenshots/13_game_island.png) | ![防沉迷弹窗](docs/screenshots/21_game_limit_modal.png) |

| 语音唤醒（8 固定响亮萌名 + 三档灵敏度） | 双套主题一键切换 & 时间制式/屏幕方向设置 |
| :---: | :---: |
| ![语音唤醒](docs/screenshots/14_wakeup_fixed.png) | ![双主题切换](docs/screenshots/22_theme_panel.png) |

| 卡通 Wi-Fi 网络（支持翻页与全键盘） | 手机直连真二维码（直达 `:9002` 学习工作台） |
| :---: | :---: |
| ![卡通WiFi](docs/screenshots/15_wifi_girl.png) | ![手机直连二维码](docs/screenshots/16_mobile_qr.png) |

| 男宝青蓝大眼屏保（带天气 & 等待时间自定义） | 女宝粉紫小睫毛大眼屏保 |
| :---: | :---: |
| ![男宝屏保](docs/screenshots/17_screensaver_boy.png) | ![女宝屏保](docs/screenshots/18_screensaver_girl.png) |

---

## 二、核心功能一览

### 1. 专为儿童打造的 3D 卡通界面与双主题换肤
- **单屏极简 6 大入口**：精简移除成人杂项入口（智能家居/电脑副屏/电子书/相册/视频/消息通知），收敛为 **影音、学习、游戏、听读、工具、设置**。
- **100% 全站男宝蓝天 / 女宝粉甜一键换肤**：打通底层 `ui_theme.c` 全局调色板与全部自定义页面，从首页、影音页、学习内页、游戏岛、语音唤醒、Wi-Fi 到萌眼屏保（女宝专属带睫毛粉紫大眼）全站联动变身。

### 2. 科学防沉迷 & 家长算术锁 & 正向学习激励
- **游戏岛防沉迷**：默认每日限玩 **5 局**（家长算术锁内可调 `3 / 5 / 10 / 不限`）；**每个小游戏每天最多只能拿 1 颗星星**，玩满今日局数弹出护眼休息提醒（家长答对随机两位数加减题可临时解锁）。
- **学习乐园大方激励（不限次数）**：**趣味识字（500 核心汉字米字格 + 听音选字）、趣味数学（10 以内糖豆点数 + 20 以内凑十法动画拆解）、古诗跟背接龙（120 首小学必背与经典古诗）、绘本故事（50 册中英双语绘本与睡前童话，206 页、412 段离线朗读音频）、英语学堂/闪卡（300+ 核心词）** 每次答对或打卡均奖励 **`+3` 颗星星币且不限次**，星星币用于儿童成长纪念与后续影音内容解锁；**听读乐园** 内置 **100 首经典儿歌/童谣故事（含 `01~35` 首带同步 LRC 歌词经典曲目与童谣故事 + `36~100` 首贝瓦/亲宝/巧虎真人童声原唱，自然数字排序、无重号清爽展示）** + 79 个网络 FM 电台。
- **星星币学习激励**：星星币独立持久化于 `/mnt/udisk/stars.conf`，学习打卡每次 `+3`、每款小游戏每天限领 `1` 颗；「家长与电源」中**修改游戏上限、重置今日局数**全部受随机算术锁保护，退出页面自动上锁。

### 3. 语音唤醒改名 & 真二维码 `:9002` 手机工作台
- **自定义唤醒词（免重编 `sair`）**：扩展 uClibc 桥接工具 `mp_cli`，直接通过原厂 `libapconfig.so` 的 `get_config` / `set_config(key, val, len)` + `sync_config()` 持久化写入 `MAIN_WAKE_WORD` 与 `MAIN_WAKE_THRESH`；内置 8 个高识别率固定萌名（智伴智伴 / 你好小智 / 小智小智 / 你好胖墩 / 你好豆豆 / 你好乐乐 / 你好宝宝 / 你好糖糖）与三档灵敏度（儿童 `0.16` / 标准 `0.22` / 防误唤醒 `0.30`），点击右上「重启生效」安全整机重启生效，杜绝热杀进程导致的死锁。
- **手机扫码学习工作台**：内置纯 C 标准 ISO/IEC 18004 二维码生成器（`qr_mini.c`），「设置 → 手机直连」直接扫码打开 `http://<设备IP>:9002` 专属「智伴宝宝学习工作台」（零外链纯局域网秒开，支持查看今日/累计学习打卡、切换男/女宝皮肤、设置防沉迷上限、重置今日局数及给宝宝上传 MP3 儿歌）。

### 4. 影音 · 音乐源（热门 / 发现 / 推荐）与小智语音点歌
- **为什么需要桥**：LX 音源是 JS 脚本（例如 `https://lx-ms.pages.dev/src/allinone/latest.js`），音箱是纯 C 程序跑不了 JS，所以由电脑/NAS 上的 `zhiban-ui/tools/music_hub.mjs` 执行音源取链、抓榜单、把音频流转回设备。设备只做三件事：拿列表、下载、本地播放。

  ```bash
  # 电脑/NAS 上（Node 18+），可选先指定音源
  node zhiban-ui/tools/music_hub.mjs --port 8766
  # 或带音源启动：
  node zhiban-ui/tools/music_hub.mjs --port 8766 --source https://lx-ms.pages.dev/src/allinone/latest.js
  ```

  > 若桥自己抓不到脚本（Node 的 `fetch` 在部分网络环境对 `lx-ms.pages.dev` 会 `fetch failed` 或挂起），用系统下载器一键投喂：
  > ```powershell
  > pwsh zhiban-ui/tools/fetch_source.ps1 -Device http://<设备IP>:9002 -Out tools/music_source.js
  > ```
  > 脚本会用 `curl.exe`（回退 `Invoke-WebRequest`）取回脚本正文，`POST /api/source {"code":...}` 直接喂给桥，顺手校验平台列表与榜单；带 `-Device` 时还会把「桥地址 + 音源链接」写进设备配置。加 `-File 本地脚本.js` 可完全离线复用。

- **设备端配置**：影音 → 音乐 → 右上「音乐源」→ 手机扫码打开 `http://<设备IP>:9002/music`，填 ① 桥地址 `http://<电脑局域网IP>:8766` ② 音源脚本链接，点「保存并加载」；页面下半部分能直接预览 热门 / 发现 / 推荐 三个榜单并点播。
- **屏幕上的三页**：热门 = 音乐源热歌榜；发现 = 本地歌单（上传/推送的 MP3 都在这）；推荐 = 飙升榜，右上「助眠」进白噪音面板。点任意一首 → 设备经桥下载到 `/mnt/udisk/music/hub_<id>.mp3` → 自动进全屏播放（黑胶 / 频谱 / 声波 / 纯享歌词），点屏幕退回列表。
- **桥的接口**：

  | 接口 | 作用 |
  | --- | --- |
  | `GET /health`、`GET /api/status` | 健康检查 / 桥与音源状态（平台列表、错误信息） |
  | `POST /api/source` `{"url":"..."}` | 下载并热加载音源脚本（也支持 `{"code":"..."}` 直接贴脚本） |
  | `GET /api/list?board=hot\|discover\|recommend` | 榜单列表（标题/歌手/key） |
  | `GET /api/search?q=关键词` | 搜索 |
  | `GET /api/resolve?source=wy&key=<id>` | 只返回可播放直链 JSON |
  | `GET /api/stream?source=wy&key=<id>` | 取链 + 下载 + 回传音频流（设备下载用） |

- **设备侧接口（局域网可直调）**：

  | 接口 | 作用 |
  | --- | --- |
  | `GET /api/music/source` / `POST /api/music/source` `{"hub":"...","src":"..."}` | 读取 / 保存音乐源与桥地址（保存时会同步通知桥加载音源） |
  | `GET /api/music/board?board=hot\|discover\|recommend` | 榜单 JSON（桥离线时回落到本地缓存） |
  | `GET /api/music/search?q=关键词` | 搜索音乐源（异步：首次回 `pending:1`，稍后再请求同一关键词拿结果） |
  | `POST /api/music/playkey` `{"source":"wy","key":"...","title":"...","artist":"..."}` | 按平台 + key 直接点播（小智 / 手机搜索后播放） |
  | `POST /api/music/playboard` `{"board":"hot","idx":0}` | 榜单点播（缓冲后自动播放） |
  | `GET /api/music/status` / `GET /api/music/list` | 当前是否在播 / 本地歌单 |
  | `POST /api/music/play` `{"q":"歌名"}` 或 `{"idx":0}` | 本地歌名模糊点播 / 按序号播放 |
  | `POST /api/music/control` `{"action":"pause\|play\|toggle\|next\|prev\|stop"}` | 播放控制 |
  | `POST /api/music/push` `{"url":"http://.../a.mp3"}` | 直链下载入库（≤32MB，兜底用） |

- **小智语音点歌（能直接查找并播放音乐源里的歌）**：桥 `zhiban-ui/tools/mcp_music_bridge.py`（纯标准库）：

  ```bash
  python3 mcp_music_bridge.py --device 192.168.1.23 --port 8765
  ```

  暴露到公网后填入小智控制台「配置智能体角色 → MCP 设置」，就能说「小智，放一首起风了」「换首周杰伦的」「放热门榜第三首」。七个工具：

  | 工具 | 作用 |
  | --- | --- |
  | `search_music(query, play=true, limit=8)` | **在音乐源里搜歌并直接播第一首**（`play=false` 只返回候选，语音里说「放第三首」再走 `play_source`） |
  | `play_board(board, index)` | 播榜单第 N 首（`hot` 热门 / `discover` 发现 / `recommend` 推荐，从 1 开始） |
  | `list_board(board, limit)` | 看榜单里有什么，回答「现在流行什么歌」 |
  | `play_source(source, key, title)` | 按平台 + key 精确点播（key 来自搜索结果） |
  | `play_music(query)` | 只在设备本地歌单找（音乐源没配时兜底） |
  | `list_music(limit)` / `music_control(action)` | 看本地歌单 / 播放控制 |

  链路：小智 → MCP 桥 → 设备 `:9002` →（设备转发）音乐源桥 `music_hub.mjs` → 取链下载 → 设备本地播放。**搜索在设备端是异步的**（先回 `pending`，MCP 桥再轮询同一关键词拿结果），所以语音点歌时屏幕不会卡住。

- **本地命令通道（无网也能用）**：`/tmp/zb_ui_cmd.json` 每 300ms 被主循环消费一次，`{"cmd":"music_play","q":"小星星"}`、`{"cmd":"music_control","q":"next"}`、`{"cmd":"music_tab","tab":1}`、`{"cmd":"screen","to":"files"}`；语音会话进行中点歌会自动排队，等这轮对话说完再开始播，避免抢音频。

---

## 三、硬件与底层修复亮点

> 📖 深度逆向分析、GPT 分区表与无损全盘备份教程详见 **[GS705B-固件分析与避坑修复指南.md](./GS705B-固件分析与避坑修复指南.md)**。

1. **彻底顶掉原厂停服桌面（无损不动 SquashFS）**：利用 `/etc/init.d/rcS` 将 `/var/upgrade` 置于 `PATH` 最前方的机制，用 `/var/upgrade/launcher` 直接拉起 `zhiban_ui`，原厂桌面全程零启动，彻底解决插电骑车充电动画抢屏、白屏及 U 盘数据传输锁屏弹窗，且随时可一键还原原厂。
2. **共享内存看门狗守护（`watchdog_guard.sh`）**：通过 `/dev/shm/app_running_list` 精准置位 `sair` / `smart_player` / `launcher` 的 `soft_watchdog_forbid=1`，彻底根治未联网或待机 74 秒循环重启。
3. **开机单次纯 ADB 模式（`pure_adb.sh`）+ 免密 Telnet**：开机单次将 USB 切为纯 ADB（`10d6:0c01`），根治 macOS 下 `mass_storage,adb` 掉线且不循环弹窗；`/var/upgrade/test.sh` 首行自带 `busybox telnetd -p 23 -l /bin/sh` 方便局域网无线维护。
4. **原生按键提示音与极致内存控制**：保留 `grab=0` 维持原厂零延迟按键音；单槽位背景内存缓存（切换壁纸立即 `free()` 旧图），全套 24 个 3D 素材仅占 `334 KB` Flash，开机运行后可支配内存仍达 **`23.8 MB / 56.3 MB`**。
5. **天气定位与时间同步修复**：自动定位改用国内稳定接口 `myip.ipip.net` + 65 城经纬度表，HTTP `Date` 自动校准北京时间（误差 `0~1s`）。
6. **5 分钟自动真熄屏护屏 & 低亮度萌眼屏保**：默认开启 **5 分钟无操作自动彻底关背光全黑休眠**（`brightness=0` + `bl_power=4`，支持语音唤醒词直接亮屏），萌眼屏保在低亮度下自动压暗，省电护屏。

---

## 四、一键下载与刷机（推荐）

1. 前往本仓库 **[Releases](https://github.com/zhaoboy9692/zhiban-ui/releases/latest)** 下载最新完整刷机包压缩包（`Zhiban1X-KidsOS-v2.0.0-flash-package.zip`）。
2. 解压后先阅读包内 `00-请先看我-刷机与使用全攻略.md`。
3. 机器人开机连接电脑（首次建议连 USB 线并点选「数据传输」），双击对应系统脚本一键刷入：
   - **macOS**：双击 `一键刷机-Mac.command`（或在终端运行 `python3 flash_tool.py`）
   - **Windows**：双击 `一键刷机-Windows.bat`
4. 刷机重启后：
   - 点首页 **「设置 → 无线网络」** 连上家中 **2.4G Wi-Fi**（芯片 `RTL8189FS` 仅支持 2.4G）；
   - 喊「智伴智伴」获取 6 位激活码并在 `xiaozhi.me` 控制台绑定，即可开启 AI 语音对话；
   - 点 **「设置 → 手机直连」** 扫码即可进入手机端宝宝学习工作台！
   - 点 **「影音 → 音乐」**：三个页签 热门 / 发现 / 推荐 的内容来自「音乐源」。先在电脑/NAS 上 `node zhiban-ui/tools/music_hub.mjs --port 8766`，再点右上「音乐源」扫码，填桥地址与音源链接即可；想让小智语音点歌，再按上文搭一个 MCP 桥。

---

## 五、目录结构与自行编译

| 目录 | 说明 |
| --- | --- |
| `zhiban-ui/` | KidsOS 桌面 C 源码（`src/`、`mp_cli/`、`third_party/`、`tools/` 含 800×480 预览渲染、音乐源桥 `music_hub.mjs` 与小智点歌 MCP 桥 `mcp_music_bridge.py`） |
| `智伴1X-小智+ZhibanOS完整刷机包/` | 完整一键刷机包（含 `flash_tool.py`、`firmware/` 最新二进制与新版 `webapp/`、24 个 3D 卡通素材、50 册离线双语绘本、500 汉字/120 首古诗与 100 首经典儿歌/真人童声原唱） |
| `docs/screenshots/` | 800×480 实渲染展示截图 |
| `xiaozhi-zhiban/` | 小智语音助手与 `xwebd` 设备侧集成组件 |
| `zhiban-studio/` | 电脑端 Studio 内容管理平台（可选） |

### 使用 Zig 交叉编译 `zhiban_ui`（ARM32 静态链接）

```bash
cd zhiban-ui
zig cc -target arm-linux-musleabihf -static -Os -s \
  -std=gnu11 -ffunction-sections -fdata-sections -Isrc -Ithird_party \
  -o build/zhiban_ui src/*.c -lm -lpthread -Wl,--gc-sections
```

### 使用 Zig 交叉编译 uClibc 桥接工具 `mp_cli`

```bash
cd zhiban-ui/mp_cli
mkdir -p /tmp/mp_cli_build ../build
zig cc -target arm-linux-gnueabihf -mcpu=cortex_a5 -Os -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-exceptions \
  -shared -nostdlib -Wl,-soname,libc.so.0 -o /tmp/mp_cli_build/libc.so.0 stub_libc.c
zig cc -target arm-linux-gnueabihf -mcpu=cortex_a5 -Os -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-exceptions \
  -shared -nostdlib -Wl,-soname,libdl.so.0 -o /tmp/mp_cli_build/libdl.so.0 stub_dl.c
zig cc -target arm-linux-gnueabihf -mcpu=cortex_a5 -Os -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-exceptions \
  -nostdlib -fno-builtin -fno-stack-protector \
  -Wl,--dynamic-linker=/lib/ld-uClibc.so.0 -Wl,--no-as-needed -Wl,--allow-shlib-undefined -s \
  -o ../build/mp_cli crt_uclibc.S mp_cli.c /tmp/mp_cli_build/libc.so.0 /tmp/mp_cli_build/libdl.so.0
```

### 在 Mac 本地 1:1 渲染 800×480 预览图（免刷真机调试 UI）

```bash
cd zhiban-ui
bash tools/build_preview.sh
ZB_ASSETS_DIR="../智伴1X-小智+ZhibanOS完整刷机包/defaults/udisk/assets" /tmp/pvobj/preview v6
# 影音入口 / 首页 与 设置子页预览
ZB_ASSETS_DIR="../智伴1X-小智+ZhibanOS完整刷机包/defaults/udisk/assets" /tmp/pvobj/preview av out
ZB_ASSETS_DIR="../智伴1X-小智+ZhibanOS完整刷机包/defaults/udisk/assets" /tmp/pvobj/preview display out
```

---

## 致谢

- 原项目作者：**李明殊**（[howill-tech/zhiban-ui](https://github.com/howill-tech/zhiban-ui)）
- 小智语音集成组件：`xiaozhi-zhiban`（许可说明见 `xiaozhi-zhiban/LICENSE`）
