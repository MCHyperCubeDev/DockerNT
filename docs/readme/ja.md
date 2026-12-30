<img src="../../web/desktop/apps-512.png" width="96" height="96" alt="dockerNT のアイコン">

# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · **日本語** · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**仮想マシンなしで x64 Linux 上で Windows 11 のプログラムを動かし、デスクトップはブラウザーで使います。**

dockerNT はユーザーモードの NT カーネルです。無改造の Windows プログラムと Microsoft 自身の DLL を普通の Linux プロセスに読み込み、x64 コードはプロセッサー上で直接動き、そのシステムコールに dockerNT が応えます。仮想マシンはありません。32 ビットのプログラムも動きます。

**1.0.3 の新機能**: フローティングボールの共有フォルダー、3D ゲームのマウス、音声専用の UDP 経路。中継で音が出ない問題、黒いページ、スクロールのちらつきを直しました。次の版の内容は `trial` イメージと下の画像にすでに入っています。画面の経路も選べ、Google マップが表示され、不安定な回線でも画面がなめらかになります。

![スタートメニューとタスクバー](../images/desktop.jpg)

| Windows の入手元 | フローティングボール |
| --- | --- |
| ![Windows の入手元](../images/setup.jpg) | <img src="../images/ball.jpg" alt="フローティングボール" width="260"> |

| プログラム一覧 | 専用タブのプログラム |
| --- | --- |
| ![プログラム一覧](../images/programs.jpg) | ![専用タブのプログラム](../images/tab.jpg) |

| 設定 | ログイン |
| --- | --- |
| ![設定](../images/settings.jpg) | ![ログイン](../images/login.jpg) |

| ウィンドウのプレビュー | タスク マネージャー |
| --- | --- |
| ![ウィンドウのプレビュー](../images/preview.jpg) | ![タスク マネージャー](../images/taskmgr.jpg) |

| 共有フォルダー | Google Chrome |
| --- | --- |
| ![共有フォルダー](../images/files.jpg) | ![Google Chrome](../images/chrome.jpg) |

<img src="../images/phone.jpg" alt="スマートフォンのデスクトップ" width="300">

[リリース](https://github.com/MCHyperCubeDev/DockerNT/releases) · [コンテナーイメージ](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [詳しい説明（英語）](../run-x64.md) · [問題を報告](https://github.com/MCHyperCubeDev/DockerNT/issues)

画像は最新のコードのものです。デスクトップは GitHub のテスト機で動く本物の英語版 Windows 11 26H2、ログイン・セットアップ・設定・フローティングボールはページそのもの（デスクトップは代用）です。

## 現状

dockerNT はまだ若く、起動しないプログラムも多くあります。各版は本物の Windows 11 26H2（英語と中国語）で自動テストされます。実機のスマートフォンや GPU での確認は少ないので、[報告](https://github.com/MCHyperCubeDev/DockerNT/issues)がいちばん役立ちます。

| 分野 | 今できること |
| --- | --- |
| 実行方法 | Docker、Linux や WSL 2 上で直接、コンテナーイメージを受け付けるクラウド |
| Windows | Microsoft からダウンロード、手元の Windows から取得（読み取りのみ）、または ISO・ESD・WIM ファイル |
| デスクトップ | アイコン、壁紙、ウィンドウ、クリップボード。大きさと鮮明さは画面に合わせます |
| シェル | ページ内の Windows 11 風タスクバーとスタート（検索、プレビュー付き）。WinUIonWeb 製 |
| タブ | プログラムごとのブラウザータブ。アプリとしてインストール可能 |
| スマートフォン | 10 本指のマルチタッチ、タッチキーボード、接続・GPU・通信量を示すボール |
| ファイル | 共有フォルダー：ページからアップロード、Windows の「ダウンロード」に入れてページから取得 |
| プログラム | Microsoft Edge、Google Chrome、エクスプローラー、メモ帳、タスク マネージャー、レジストリ エディター、`cmd.exe` |
| 32 ビット | Windows の 32 ビット部分で動作（自動で準備） |
| グラフィックス | Direct3D 11 は WebGPU でブラウザー側の GPU。なければプロセッサー |
| サウンド | ブラウザーで再生。録音は無音 |
| ネットワーク | UDP 直接または TURN 中継、だめなら TCP。弱い回線ではコマ数より先に画質を下げます |
| 共同利用 | パスワードと、全員が離れると Windows を元に戻す公開モード（初期状態はオフ） |

動くのは x64 と 32 ビット x86 のプログラムです。ARM64 のプログラムは動きません。

未対応：ストアアプリ、GPU での Direct3D 12、印刷、録音。

**セキュリティについて。** ファイルの権限など Windows 自身の境界は内部では強制されません。信頼できないものを開かないでください。直接実行ではプログラムがあなたのファイルに届き、Docker ではコンテナー内だけです。ページは HTTPS でのみ公開してください。

## インストール

x64 プロセッサー、4 GB のメモリー、約 15 GB の空き容量、Windows 11 のライセンスが必要です。仮想マシンも `--privileged` も不要です。

1. [リリース](https://github.com/MCHyperCubeDev/DockerNT/releases)から `dockernt-1.0.3-x64.zip` をダウンロードして展開します。
2. Windows では [Docker Desktop](https://www.docker.com/products/docker-desktop/) を起動し（または管理者として `wsl --install -d Ubuntu-24.04`）、`dockernt.cmd` をダブルクリックします。ブラウザーが開き、パスワードはウィンドウに表示されます。
3. Windows の入手元を選び、Microsoft の条項に同意します。zip とイメージに Windows のファイルは含まれません。準備ができるとデスクトップが表示されます。

Linux（Ubuntu 24.04）：

```sh
bash dockernt.sh            # Docker が動いていれば使う
bash dockernt.sh --direct   # Docker を使わない
```

Docker だけの場合。実行後 <http://127.0.0.1:8080> を開きます：

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

Altare などのクラウド：イメージ `ghcr.io/mchypercubedev/dockernt:1.0.3`、ポート `8080`（HTTP と WebSocket）、データフォルダー `/data`（15 GB）、メモリー 4 GB、起動コマンドは空。`DOCKERNT_PASSWORD`（12 文字以上、数字のみ不可、6 種類以上の文字）と `TZ`（例 `Asia/Tokyo`）を設定します。

[詳しいインストール（英語）](../run-x64.md)

## 使い方

タップはクリック、長押しは右クリック、1 本指でスクロール、2 本指で拡大縮小。端のボールを開くと、フレームレート、遅延、画面・音声・入力の経路、通信量、GPU の使用状況、タッチキーボード、共有フォルダー、全画面、タブモード、設定があります。

ほかのコマンドは `stop`、`reinstall`、`uninstall`（例：`dockernt.cmd stop`）。更新は新しい版を同じフォルダーに展開するか、イメージのタグを変えます。Windows は残ります。

## しくみ

![dockerNT の構成：無改造のプログラム、Windows の DLL、seccomp で捕まえるシステムコール、dockerNT のカーネル・ドライバー・シェル、Linux とブラウザー](../images/dockernt-architecture.svg)

- **読み込み。** `ntdll.dll` とプログラムをマップし、Windows がする準備をして、あとは Microsoft のローダーに任せます。
- **システムコール。** seccomp フィルターが捕まえ、dockerNT が処理します。番号は起動時に DLL から読むので、特定のビルドに依存しません。
- **プロセス。** Windows のプロセスは 1 つずつ Linux のプロセスです。ウィンドウなどの共有物は全プロセスがマップするメモリーにあります。
- **シェル。** アイコンとフォルダーウィンドウは Microsoft のコード、タスクバーとスタートは dockerNT の Web ページです。
- **グラフィックス。** Direct3D ランタイムが dockerNT の表示ドライバーを読み込み、描画はブラウザーの WebGPU へ。使えなければ Microsoft のソフトウェアレンダラーです。
- **画面と音。** ブラウザーは変化した部分を表示し、動画を自分でデコードし、ドラッグ中のウィンドウを動かします。

[アーキテクチャ](../architecture.md)

## ドキュメント

- [詳しい説明（英語）](../run-x64.md): 実行方法、設定、トラブル対応
- [アーキテクチャ](../architecture.md): 各部のしくみ
- [開発](../run-x64.md#build): ビルド、デバッグ、テスト
- [ロードマップ](../webnt-roadmap.md): できたことと今後
- [版の履歴](https://github.com/MCHyperCubeDev/DockerNT/releases): 各版の内容
- [PocketNT](../pocketnt.md): dockerNT の元になったプロジェクト

## クリーンルーム

dockerNT は PocketNT の独自コードと私たちの変更からなり、公開文書、公開された構造体の配置、Windows プログラムの実行時の観察に基づいて書かれています。Microsoft のコードもファイルも含みません。

## 謝辞

Android で Windows プログラムを動かす everettjf の [PocketNT](https://github.com/everettjf/PocketNT) に感謝します。dockerNT はその上に作られています。

Furry-Xiyi の [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb) に感謝します。Vue 向けの WinUI 3 コントロール（アクリル対応、MIT ライセンス）で、dockerNT のページはこれで作られています。Web アプリを Windows 11 らしくしたい方におすすめです。気に入ったらスターを。

## ライセンス

[GPL-3.0](../../LICENSE) と、名称・アイコンに関する PocketNT の[追加条項](../../ADDITIONAL-TERMS.md)。利用、研究、変更、共有ができます。配布する派生物は同じライセンスでソースを付けてください。対象は dockerNT だけで、Windows や実行するプログラムはそれぞれのライセンスに従います。

### 名称とアイコン

dockerNT（1.0 より前は WebNT）は PocketNT の変更版で、独自の名称とアイコンを持ちます。PocketNT、Docker, Inc.、Microsoft とは関係のない独立プロジェクトです。Windows は Microsoft の商標です。
