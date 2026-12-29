# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · [日本語](ja.md) · **한국어** · [Español](es.md) · [Русский](ru.md)

**x64 Linux에서 가상 머신 없이 Windows 11 프로그램을 실행하고, 데스크톱을 브라우저에 표시합니다.**

dockerNT는 사용자 모드 NT 커널입니다. Windows 자체 DLL의 시스템 호출에 응답하며, 수정하지 않은 x64 프로그램을 프로세서에서 직접 실행합니다.

![작업 표시줄과 시작](../images/desktop.jpg)

## 특징

- **가상 머신 없음.** KVM, `--privileged`, root 없이 일반 컨테이너로 실행됩니다. 64비트와 32비트 프로그램이 실행됩니다.
- **세 가지 실행 방법.** Docker, Linux 또는 WSL 2에서 직접, 또는 컨테이너 이미지를 받는 클라우드.
- **Windows 11 작업 표시줄과 시작 메뉴** 를 페이지에서 제공합니다. 창 미리 보기, 소리, 전체 화면을 지원하고 화면 크기와 선명도를 따릅니다.
- **프로그램마다 탭.** 각 프로그램을 별도의 브라우저 탭으로 열고 앱으로 설치할 수 있습니다.
- **휴대폰과 태블릿.** 최대 10손가락 멀티터치. 플로팅 볼에서 터치 키보드, 연결, GPU, 데이터 사용량을 확인합니다.
- **느린 회선 대응.** 동영상 디코딩과 드래그 중인 창 합성은 브라우저가 맡고, 소리와 입력은 별도 연결을 쓰며 가능하면 UDP입니다.
- **내 그래픽 카드로 그리기.** Edge, Chrome 같은 Direct3D 11 프로그램은 WebGPU로 브라우저를 연 기기의 GPU를 쓸 수 있습니다.
- **공용 모드.** 기본은 꺼짐. 모두 떠나면 Windows가 원래 상태로 돌아갑니다.
- **Windows 원본 세 가지.** Microsoft 다운로드, 내 컴퓨터의 Windows(읽기만), 또는 ISO·ESD·WIM 파일.
- **Microsoft 파일은 포함되지 않습니다.** Windows 11 라이선스가 필요합니다.

**개발 버전에 있고 다음 릴리스에 포함:** 설정 페이지, TURN 중계와 UDP/TCP 선택, 약한 회선에서 프레임보다 화질을 먼저 낮추기, 실험 기능인 그리기 명령 전송.

| 프로그램마다 탭 | 설정(다음 릴리스) |
| --- | --- |
| ![프로그램마다 탭](../images/programs.jpg) | ![설정(다음 릴리스)](../images/settings.jpg) |

| Edge | 플로팅 볼 |
| --- | --- |
| ![Edge](../images/edge.jpg) | <img src="../images/ball.jpg" alt="플로팅 볼" width="220"> |

지금까지 확인: Edge, Chrome, 탐색기, 메모장, 작업 관리자, `cmd.exe`

## 설치

x64 프로세서, 메모리 4 GB, 약 15 GB의 여유 공간이 필요합니다. [릴리스](https://github.com/MCHyperCubeDev/DockerNT/releases)에서 `dockernt-1.0.1-x64.zip`을 받아 압축을 풉니다.

### Windows

1. [Docker Desktop](https://www.docker.com/products/docker-desktop/)을 시작합니다. Docker가 없으면 관리자 권한으로 `wsl --install -d Ubuntu-24.04`를 실행합니다.
2. `dockernt.cmd`를 두 번 클릭합니다. 브라우저가 열리고 비밀번호는 시작 창에 표시됩니다.
3. Windows를 가져올 곳을 고릅니다. 설치가 끝나면 데스크톱이 자동으로 나타납니다.

### Linux (Ubuntu 24.04)

```sh
bash dockernt.sh            # Docker가 실행 중이면 사용
bash dockernt.sh --direct   # Docker 없이 실행
```

### zip 없이 Docker만으로

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.1
```

그런 다음 <http://127.0.0.1:8080>을 엽니다.

### 클라우드 플랫폼 (예: Altare)

| 항목 | 값 |
| --- | --- |
| 이미지 | `ghcr.io/mchypercubedev/dockernt:1.0.1` |
| 포트 | `8080` (HTTP와 WebSocket) |
| 데이터 폴더 | `/data`, 15 GB |
| 메모리 | 4 GB |
| 시작 명령 | 비워 둠 |
| `DOCKERNT_PASSWORD` | 12자 이상, 숫자만으로는 안 되며 서로 다른 문자 6개 이상 |
| `TZ` | 시간대, 예: `Asia/Seoul`. 지정하지 않으면 UTC |

앱 주소를 열고 로그인한 뒤 다운로드를 선택합니다. 시작하지 못하면 페이지에 이유가 표시됩니다. 페이지는 반드시 HTTPS로만 공개하세요.

## 사용

- 다른 명령은 `stop`(중지), `reinstall`(재설치), `uninstall`(삭제)입니다. 예: `dockernt.cmd stop`
- **업데이트:** 시작 창을 닫고 새 버전을 기존 폴더에 덮어쓴 뒤 다시 시작합니다. 클라우드에서는 이미지 태그를 바꿉니다. 설치된 Windows는 유지됩니다.
- **GPU 사용 확인:** 페이지 가장자리의 볼을 클릭하면 열리는 창에 표시됩니다. 또는 데스크톱의 Edge에서 `edge://gpu`를 엽니다. `dockerNT Graphics`는 내 그래픽 카드, `Microsoft Basic Render Driver`나 “Software only”는 프로세서입니다. 변경한 뒤에는 Edge를 다시 여세요. 주소 끝에 `?gpu=0`을 붙이면 꺼집니다.

[자세한 설명(영어)](../run-x64.md)

## 제한 사항

- 스토어 앱은 실행되지 않고, Direct3D 12는 그래픽 카드를 쓰지 못합니다. 녹음은 무음입니다.
- WebGPU 그리기는 주로 소프트웨어 어댑터로 시험했으며 실제 GPU와 휴대폰에서는 거의 시험하지 않았습니다.
- 1.0.1에서는 UDP 연결 중 동영상이 끊길 수 있습니다. 주소에 `?udp=0`을 붙이세요.
- 파일 권한 같은 Windows 자체의 보안 경계는 내부에서 강제되지 않습니다. 신뢰할 수 없는 것은 열지 마세요. 직접 실행하면 프로그램이 내 파일에 접근할 수 있고, Docker에서는 컨테이너 안만 접근합니다.

## 추천: WinUIonWeb

dockerNT의 웹 페이지(로그인, 설치, 설정, 플로팅 볼)는 Furry-Xiyi의 [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb)으로 만들었습니다. Vue용 WinUI 3 컨트롤(아크릴 지원, MIT 라이선스)입니다. 웹 앱에 Windows 11 느낌을 주고 싶다면 사용해 보고 별을 눌러 주세요.

## 더 보기

[빌드와 세부 정보](../run-x64.md) · [아키텍처](../architecture.md) · [로드맵](../webnt-roadmap.md) · [문제 신고](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT는 1.0 이전에 WebNT라는 이름이었으며, Android에서 Windows 프로그램을 실행하는 [PocketNT](../pocketnt.md)에서 파생되었습니다. 라이선스: [GPL-3.0](../../LICENSE). Docker, Inc. 및 Microsoft와 관련이 없습니다.
