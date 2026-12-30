<img src="../../web/desktop/apps-512.png" width="96" height="96" alt="dockerNT 圖示">

# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · **繁體中文** · [日本語](ja.md) · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**在 x64 Linux 上執行 Windows 11 程式，不用虛擬機器，桌面就在瀏覽器裡。**

dockerNT 是一個使用者模式的 NT 核心。它把未經修改的 Windows 程式和微軟自己的 DLL 載入一般的 Linux 處理程序，x64 程式碼直接在處理器上執行，程式發出的系統呼叫由它回應。沒有虛擬機器。32 位元程式也能執行。

**1.0.3 的新內容**: 懸浮球裡的共用資料夾、3D 遊戲的滑鼠視角、聲音單獨走 UDP；修正了中繼時沒有聲音、網頁黑畫面和捲動撕裂。下一版的內容已經在 `trial` 映像和下面的截圖裡：畫面的線路也能選、Google 地圖能顯示、網路波動時畫面更平順。

![開始功能表和工作列](../images/desktop-zh.jpg)

| 選擇 Windows 的來源 | 懸浮球 |
| --- | --- |
| ![選擇 Windows 的來源](../images/setup-zh.jpg) | <img src="../images/ball-zh.jpg" alt="懸浮球" width="260"> |

| 程式清單 | 獨立分頁裡的程式 |
| --- | --- |
| ![程式清單](../images/programs-zh.jpg) | ![獨立分頁裡的程式](../images/tab-zh.jpg) |

| 設定頁 | 登入 |
| --- | --- |
| ![設定頁](../images/settings-zh.jpg) | ![登入](../images/login-zh.jpg) |

| 視窗預覽 | 工作管理員 |
| --- | --- |
| ![視窗預覽](../images/preview-zh.jpg) | ![工作管理員](../images/taskmgr-zh.jpg) |

| 共用資料夾 | Google Chrome |
| --- | --- |
| ![共用資料夾](../images/files.jpg) | ![Google Chrome](../images/chrome.jpg) |

<img src="../images/phone-zh.jpg" alt="手機上的桌面" width="300">

[發布頁](https://github.com/MCHyperCubeDev/DockerNT/releases) · [容器映像](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [詳細說明（英文）](../run-x64.md) · [回報問題](https://github.com/MCHyperCubeDev/DockerNT/issues)

這些截圖來自最新的程式碼：桌面是 GitHub 測試機上真實的 Windows 11 26H2（簡體中文版，個別截圖是英文版）；登入、引導、設定和懸浮球是網頁本身，配的是模擬桌面。

## 現況

dockerNT 還很年輕，很多程式暫時打不開。每個版本都用真實的中文和英文 Windows 11 26H2 自動測試。真實手機和顯示卡上測得很少，所以[你的回報](https://github.com/MCHyperCubeDev/DockerNT/issues)在這裡最有用。

| 方面 | 目前可用 |
| --- | --- |
| 執行方式 | Docker；直接在 Linux 或 WSL 2 上執行；接受容器映像的雲端平台 |
| Windows 來源 | 從微軟下載、擷取本機的 Windows（唯讀），或自己的 ISO、ESD、WIM 檔案 |
| 桌面 | 圖示、桌布、視窗、剪貼簿；大小和清晰度跟隨你的螢幕 |
| 殼層 | 網頁版 Windows 11 工作列和開始功能表，含搜尋和視窗預覽，用 WinUIonWeb 製作 |
| 分頁 | 每個程式一個瀏覽器分頁，可以安裝成應用程式 |
| 手機 | 十指多點觸控、觸控鍵盤；懸浮球裡看連線、顯示卡和流量 |
| 檔案 | 共用資料夾：在網頁裡上傳；在 Windows 裡拖進「下載」即可在網頁裡下載 |
| 程式 | Microsoft Edge、Google Chrome、檔案總管、記事本、工作管理員、登錄編輯程式、`cmd.exe` |
| 32 位元程式 | 用 Windows 的 32 位元部分執行，自動裝好 |
| 圖形 | Direct3D 11 透過 WebGPU 使用開啟網頁那台裝置的顯示卡；否則用處理器 |
| 聲音 | 程式的聲音在瀏覽器裡播放；錄音是靜音 |
| 網路 | UDP 直連或 TURN 中繼，不通時走 TCP；弱網時先降畫質、後減影格 |
| 共用 | 密碼保護；公共模式（預設關閉）在所有人離開後把 Windows 復原 |

dockerNT 執行 x64 和 32 位元 x86 程式，不執行 ARM64 程式。

尚未支援：市集應用程式、用顯示卡跑 Direct3D 12、列印和錄音。

**安全說明。** Windows 自己的安全邊界（例如檔案權限）在內部只保存、不強制執行。不要用 dockerNT 開啟不信任的內容。直接執行時程式能存取你的檔案，用 Docker 時只能存取容器內部。網頁只透過 HTTPS 對外提供。

## 安裝

需要 x64 處理器、4 GB 記憶體、約 15 GB 可用空間和 Windows 11 授權。不需要虛擬機器和 `--privileged`。

1. 從[發布頁](https://github.com/MCHyperCubeDev/DockerNT/releases)下載 `dockernt-1.0.3-x64.zip` 並解壓縮。
2. Windows 上啟動 [Docker Desktop](https://www.docker.com/products/docker-desktop/)（或以系統管理員身分執行 `wsl --install -d Ubuntu-24.04`），按兩下 `dockernt.cmd`。瀏覽器自動開啟，密碼顯示在啟動視窗裡。
3. 選擇 Windows 的來源並接受微軟的條款。zip 和映像裡不含任何 Windows 檔案。裝好後自動進入桌面。

Linux（Ubuntu 24.04）：

```sh
bash dockernt.sh            # 有 Docker 就用 Docker
bash dockernt.sh --direct   # 不用 Docker
```

只用 Docker，之後開啟 <http://127.0.0.1:8080>：

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

雲端平台（例如 Altare）：映像 `ghcr.io/mchypercubedev/dockernt:1.0.3`，連接埠 `8080`（HTTP 和 WebSocket），資料夾 `/data`（15 GB），記憶體 4 GB，啟動命令留空。設定 `DOCKERNT_PASSWORD`（至少 12 個字元，不能全是數字，至少 6 種不同字元）和 `TZ`（例如 `Asia/Taipei`）。

[詳細的安裝說明（英文）](../run-x64.md)

## 使用

點一下是按一下，長按是右鍵，單指捲動，雙指縮放。頁面邊上的懸浮球裡有影格率、延遲、畫面聲音鍵鼠的線路、流量、是否用了顯示卡、觸控鍵盤、共用資料夾、全螢幕、多分頁模式和設定。

其他命令有 `stop`、`reinstall`、`uninstall`，例如 `dockernt.cmd stop`。升級時用新版覆蓋原資料夾，或改映像標籤；裝好的 Windows 會保留。

## 運作原理

![dockerNT 的架構，由上到下：未修改的程式；Windows 自帶的 DLL；用 seccomp 攔截的系統呼叫；dockerNT 的核心、驅動程式和殼層；Linux 和瀏覽器](../images/dockernt-architecture.svg)

- **載入。** dockerNT 對應 `ntdll.dll` 和程式，備妥 Windows 本該準備的東西，其餘交給微軟自己的載入器。
- **系統呼叫。** seccomp 篩選器攔截 Windows 程式碼的系統呼叫，由 dockerNT 處理。呼叫編號在啟動時從 DLL 讀出，因此不綁定某一個 Windows 版本。
- **處理程序。** 每個 Windows 處理程序是一個 Linux 處理程序。視窗、登錄變更和共用核心物件放在所有處理程序都對應的記憶體裡。
- **殼層。** 桌面圖示和資料夾視窗是微軟的程式碼；工作列和開始功能表是 dockerNT 自己的網頁。
- **圖形。** 微軟的 Direct3D 執行階段載入 dockerNT 的顯示驅動程式，繪圖交給瀏覽器的 WebGPU。無法使用時由微軟的軟體轉譯器繪製。
- **畫面和聲音。** 瀏覽器只接收變化的部分，自己解碼影片，拖曳視窗也在瀏覽器裡完成。

[架構](../architecture.md)

## 文件

- [詳細說明（英文）](../run-x64.md): 各種執行方式、設定和疑難排解
- [架構](../architecture.md): 每個部分如何運作
- [開發](../run-x64.md#build): 建置、命令列執行、偵錯、測試
- [路線圖](../webnt-roadmap.md): 已完成和接下來要做的
- [版本紀錄](https://github.com/MCHyperCubeDev/DockerNT/releases): 每個版本帶來了什麼
- [PocketNT](../pocketnt.md): dockerNT 的上游專案

## 淨室實作

dockerNT 由 PocketNT 的原創程式碼和我們的修改組成，依據公開文件、公開的結構配置，以及對 Windows 程式執行行為的觀察寫成。不含微軟程式碼，也不含任何微軟檔案。

## 致謝

感謝 everettjf 的 [PocketNT](https://github.com/everettjf/PocketNT)：它讓 Windows 程式在 Android 上執行，dockerNT 就建立在它之上。

感謝 Furry-Xiyi 的 [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb)：網頁上的 WinUI 3 控制項（Vue），帶壓克力效果，MIT 授權。dockerNT 的網頁就是用它做的。想讓你的網頁應用有 Windows 11 的外觀和手感，推薦試試，也歡迎給它一顆星。

## 授權

[GPL-3.0](../../LICENSE)，外加 PocketNT 關於名稱和圖示的[附加條款](../../ADDITIONAL-TERMS.md)。你可以使用、研究、修改和分享 dockerNT；基於它散布的東西要用同一授權並附原始碼。授權只涵蓋 dockerNT，Windows 和你執行的程式各有自己的授權。

### 名稱和圖示

dockerNT（1.0 之前叫 WebNT）是 PocketNT 的修改版，使用自己的名稱和圖示。它是獨立專案，與 PocketNT、Docker, Inc. 和微軟無關。Windows 是微軟的商標。
