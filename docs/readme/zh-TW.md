# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · **繁體中文** · [日本語](ja.md) · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**在 x64 Linux 上執行 Windows 11 程式，不用虛擬機器，桌面就在瀏覽器裡。**

dockerNT 是一個使用者模式的 NT 核心，直接回應 Windows 內建 DLL 的系統呼叫。未經修改的 x64 程式直接在處理器上執行。

![桌面上的工作管理員和檔案總管](../images/desktop.jpg)

## 特色

- **不用虛擬機器。** 不需要 KVM、`--privileged` 或 root 權限，一般容器就能執行。
- **三種執行方式。** Docker；直接在 Linux 或 WSL 2 上執行；只接受容器映像的雲端平台。
- **全部在瀏覽器裡完成。** 安裝、桌面、聲音、全螢幕都在網頁裡，桌面大小跟隨瀏覽器視窗。
- **用你自己的顯示卡繪製。** Edge、Chrome 等使用 Direct3D 11 的程式，可以透過 WebGPU 用開啟網頁的那台裝置的顯示卡繪製。瀏覽器不支援 WebGPU 時改用處理器。
- **三種 Windows 來源。** 從微軟下載、擷取本機的 Windows（只讀取，不更動），或使用自己的 ISO、ESD、WIM 檔案。
- **不含任何微軟檔案。** 你需要有 Windows 11 授權。

| Edge | |
| --- | --- |
| ![Microsoft Edge 開啟網頁](../images/edge.jpg) | 已經試過：Edge、Chrome、檔案總管、記事本、工作管理員、`cmd.exe` |

## 部署教學

需要 x64 處理器、4 GB 記憶體和約 15 GB 可用空間。從[發行頁面](https://github.com/MCHyperCubeDev/DockerNT/releases)下載 `dockernt-1.0.0-x64.zip` 並解壓縮。

### Windows

1. 啟動 [Docker Desktop](https://www.docker.com/products/docker-desktop/)。沒有 Docker 的話，以系統管理員身分執行 `wsl --install -d Ubuntu-24.04`。
2. 按兩下 `dockernt.cmd`，瀏覽器會自動開啟，密碼顯示在啟動視窗裡。
3. 選擇 Windows 的來源。安裝好後會自動進入桌面。

### Linux（Ubuntu 24.04）

```sh
bash dockernt.sh            # 有 Docker 就用 Docker
bash dockernt.sh --direct   # 不用 Docker
```

### 只用 Docker，不下載 zip

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.0
```

然後開啟 <http://127.0.0.1:8080>。

### 雲端平台（例如 Altare）

| 欄位 | 填寫 |
| --- | --- |
| 映像 | `ghcr.io/mchypercubedev/dockernt:1.0.0` |
| 連接埠 | `8080`（HTTP 和 WebSocket） |
| 資料夾 | `/data`，15 GB |
| 記憶體 | 4 GB |
| 啟動命令 | 留空 |
| `DOCKERNT_PASSWORD` | 至少 12 個字元，不能全是數字，至少 6 種不同的字元 |
| `TZ` | 時區，例如 `Asia/Taipei`；不填是 UTC |

開啟應用程式的網址，登入後選擇從微軟下載。啟動失敗時，網頁會寫明原因。請只透過 HTTPS 對外提供這個網頁。

## 使用

- 其他命令有 `stop`（停止）、`reinstall`（重新安裝）、`uninstall`（刪除），例如 `dockernt.cmd stop`。
- **升級：** 關掉啟動視窗，用新版覆蓋原資料夾，再重新啟動。雲端平台上改映像的版本標籤即可。安裝好的 Windows 會保留。
- **怎麼看有沒有用顯示卡：** 點一下頁面邊上的懸浮球，彈出的視窗裡會寫明。也可以在桌面裡的 Edge 開啟 `edge://gpu`。`dockerNT Graphics` 表示用了你的顯示卡，`Microsoft Basic Render Driver` 或 “Software only” 表示用的是處理器。更改後要重開 Edge；在網址末尾加 `?gpu=0` 可以關閉顯示卡繪製。

[詳細說明（英文）](../run-x64.md)

## 已知限制

- 不支援 32 位元程式和市集應用程式，Direct3D 12 不能用顯示卡；錄音是靜音。
- WebGPU 繪製只用軟體顯示卡測試過，還沒有在真實顯示卡上確認。
- 內部不強制執行 Windows 自己的安全界線（例如檔案權限），請不要開啟不信任的內容。直接執行時，程式能存取你的檔案；用 Docker 時只能存取容器內部。

## 更多

[建置和細節](../run-x64.md) · [架構](../architecture.md) · [路線圖](../webnt-roadmap.md) · [回報問題](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT 在 1.0 之前叫 WebNT，衍生自在 Android 上執行 Windows 程式的 [PocketNT](../pocketnt.md)。授權：[GPL-3.0](../../LICENSE)。本專案與 Docker, Inc. 和微軟無關。
