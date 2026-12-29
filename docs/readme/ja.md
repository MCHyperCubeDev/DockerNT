# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · **日本語** · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**x64 Linux で Windows 11 のプログラムを仮想マシンなしで実行し、デスクトップをブラウザーに表示します。**

dockerNT はユーザーモードで動く NT カーネルです。Windows 自身の DLL が出すシステムコールに応答し、無改造の x64 プログラムをプロセッサ上で直接実行します。

![タスクバーとスタート](../images/desktop.jpg)

## 特徴

- **仮想マシン不要。** KVM も `--privileged` も root も不要で、普通のコンテナで動きます。64 ビットと 32 ビットのプログラムが動きます。
- **3 つの実行方法。** Docker、Linux や WSL 2 で直接、またはコンテナイメージを受け付けるクラウド。
- **Windows 11 のタスクバーとスタート** をページ内に用意。ウィンドウのプレビュー、音声、全画面に対応し、画面の大きさと解像度に合わせます。
- **プログラムごとのタブ。** 各プログラムをブラウザーの別タブで開き、アプリとしてインストールできます。
- **スマートフォンとタブレット。** 最大 10 本指のマルチタッチ。フローティングボールからタッチキーボード、接続、GPU、通信量を確認できます。
- **遅い回線向け。** 動画のデコードとドラッグ中のウィンドウ合成はブラウザー側。音声と入力は専用の接続を使い、可能なら UDP です。
- **あなたの GPU で描画。** Edge や Chrome などの Direct3D 11 プログラムは、WebGPU でブラウザー側の端末の GPU を使えます。
- **公開モード。** 初期状態はオフ。全員が離れると Windows が元の状態に戻ります。
- **Windows の入手元は 3 つ。** Microsoft からのダウンロード、お使いの PC の Windows（読み取りのみ）、または ISO・ESD・WIM ファイル。
- **Microsoft のファイルは含みません。** Windows 11 のライセンスが必要です。

**開発版にあり、次のリリースで提供：** 設定ページ、TURN 中継と UDP/TCP の選択、弱い回線ではフレーム数より先に画質を下げる制御、実験機能の描画コマンド送信。

| プログラムごとのタブ | 設定（次のリリース） |
| --- | --- |
| ![プログラムごとのタブ](../images/programs.jpg) | ![設定（次のリリース）](../images/settings.jpg) |

| Edge | フローティングボール |
| --- | --- |
| ![Edge](../images/edge.jpg) | <img src="../images/ball.jpg" alt="フローティングボール" width="220"> |

確認済み：Edge、Chrome、エクスプローラー、メモ帳、タスク マネージャー、`cmd.exe`

## インストール

x64 プロセッサ、4 GB のメモリ、約 15 GB の空き容量が必要です。[リリース](https://github.com/MCHyperCubeDev/DockerNT/releases)から `dockernt-1.0.1-x64.zip` をダウンロードして展開します。

### Windows

1. [Docker Desktop](https://www.docker.com/products/docker-desktop/) を起動します。Docker がない場合は、管理者として `wsl --install -d Ubuntu-24.04` を実行します。
2. `dockernt.cmd` をダブルクリックします。ブラウザーが開きます。パスワードは起動したウィンドウに表示されます。
3. Windows の入手元を選びます。インストールが終わると自動でデスクトップが表示されます。

### Linux（Ubuntu 24.04）

```sh
bash dockernt.sh            # Docker が動いていれば使う
bash dockernt.sh --direct   # Docker を使わない
```

### zip を使わず Docker だけで

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.1
```

その後 <http://127.0.0.1:8080> を開きます。

### クラウドプラットフォーム（Altare など）

| 項目 | 値 |
| --- | --- |
| イメージ | `ghcr.io/mchypercubedev/dockernt:1.0.1` |
| ポート | `8080`（HTTP と WebSocket） |
| データフォルダー | `/data`、15 GB |
| メモリ | 4 GB |
| 起動コマンド | 空のまま |
| `DOCKERNT_PASSWORD` | 12 文字以上、数字だけは不可、6 種類以上の文字 |
| `TZ` | タイムゾーン。例：`Asia/Tokyo`。指定しなければ UTC |

アプリのアドレスを開いてログインし、ダウンロードを選びます。起動に失敗したときは、ページに理由が表示されます。ページは必ず HTTPS で公開してください。

## 使い方

- ほかのコマンドは `stop`（停止）、`reinstall`（再インストール）、`uninstall`（削除）です。例：`dockernt.cmd stop`
- **更新：** 起動したウィンドウを閉じ、新しい版を元のフォルダーに上書きして、もう一度起動します。クラウドではイメージのタグを変えます。インストール済みの Windows は残ります。
- **GPU が使われているか：** ページの端にあるボールをクリックすると、開いたパネルに表示されます。または、デスクトップの Edge で `edge://gpu` を開きます。`dockerNT Graphics` なら手元の GPU、`Microsoft Basic Render Driver` や “Software only” なら CPU です。変更後は Edge を開き直してください。アドレスの末尾に `?gpu=0` を付けると GPU を使いません。

[詳しい説明（英語）](../run-x64.md)

## 制限

- ストアアプリは動きません。Direct3D 12 は GPU を使えません。録音は無音になります。
- WebGPU 描画のテストは主にソフトウェア アダプターで、実機の GPU やスマートフォンではあまり確認していません。
- 1.0.1 では UDP 接続中に動画がカクつくことがあります。アドレスに `?udp=0` を付けてください。
- ファイルのアクセス許可など、Windows 自身の境界は内部では強制されません。信頼できないものは開かないでください。直接実行ではプログラムがあなたのファイルにアクセスできます。Docker ではコンテナー内だけです。

## おすすめ：WinUIonWeb

dockerNT のページ（ログイン、セットアップ、設定、フローティングボール）は Furry-Xiyi 氏の [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb) で作っています。Vue 向けの WinUI 3 風コントロール（アクリル対応、MIT ライセンス）です。Web アプリを Windows 11 らしくしたい方はぜひ試して、スターを付けてください。

## その他

[ビルドと詳細](../run-x64.md) · [アーキテクチャ](../architecture.md) · [ロードマップ](../webnt-roadmap.md) · [問題を報告](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT は 1.0 より前は WebNT という名前でした。Android で Windows プログラムを動かす [PocketNT](../pocketnt.md) から派生しています。ライセンス：[GPL-3.0](../../LICENSE)。Docker, Inc. および Microsoft とは関係ありません。
