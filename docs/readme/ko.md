<img src="../../web/desktop/apps-512.png" width="96" height="96" alt="dockerNT 아이콘">

# dockerNT

[English](../../README.md) · [简体中文](zh-CN.md) · [繁體中文](zh-TW.md) · [日本語](ja.md) · **한국어** · [Español](es.md) · [Русский](ru.md)

**가상 머신 없이 x64 Linux에서 Windows 11 프로그램을 실행하고, 바탕 화면은 브라우저에서 사용합니다.**

dockerNT는 사용자 모드 NT 커널입니다. 수정하지 않은 Windows 프로그램과 Microsoft의 DLL을 일반 Linux 프로세스에 올리면 x64 코드는 프로세서에서 직접 실행되고, 시스템 호출에는 dockerNT가 응답합니다. 가상 머신은 없습니다. 32비트 프로그램도 실행됩니다.

**1.0.3의 새 기능**: 플로팅 볼의 공유 폴더, 3D 게임의 마우스, 소리 전용 UDP 경로. 중계 시 무음, 검은 페이지, 스크롤 찢김을 고쳤습니다. 다음 버전의 내용은 `trial` 이미지와 아래 그림에 이미 들어 있습니다: 화면 경로 선택, Google 지도 표시, 불안정한 회선에서 더 고른 화면.

![시작 메뉴와 작업 표시줄](../images/desktop.jpg)

| Windows를 가져올 곳 | 플로팅 볼 |
| --- | --- |
| ![Windows를 가져올 곳](../images/setup.jpg) | <img src="../images/ball.jpg" alt="플로팅 볼" width="260"> |

| 프로그램 목록 | 전용 탭의 프로그램 |
| --- | --- |
| ![프로그램 목록](../images/programs.jpg) | ![전용 탭의 프로그램](../images/tab.jpg) |

| 설정 | 로그인 |
| --- | --- |
| ![설정](../images/settings.jpg) | ![로그인](../images/login.jpg) |

| 창 미리 보기 | 작업 관리자 |
| --- | --- |
| ![창 미리 보기](../images/preview.jpg) | ![작업 관리자](../images/taskmgr.jpg) |

| 공유 폴더 | Google Chrome |
| --- | --- |
| ![공유 폴더](../images/files.jpg) | ![Google Chrome](../images/chrome.jpg) |

<img src="../images/phone.jpg" alt="휴대전화의 바탕 화면" width="300">

[릴리스](https://github.com/MCHyperCubeDev/DockerNT/releases) · [컨테이너 이미지](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [자세한 설명(영어)](../run-x64.md) · [문제 신고](https://github.com/MCHyperCubeDev/DockerNT/issues)

그림은 최신 코드의 것입니다. 바탕 화면은 GitHub 테스트 컴퓨터의 실제 영어판 Windows 11 26H2이고, 로그인·설치·설정·플로팅 볼은 페이지 자체(대용 바탕 화면)입니다.

## 현황

dockerNT는 아직 초기 단계라 실행되지 않는 프로그램이 많습니다. 모든 버전은 실제 Windows 11 26H2(영어, 중국어)로 자동 테스트합니다. 실제 휴대전화와 그래픽 카드에서는 거의 시험하지 못해 [여러분의 신고](https://github.com/MCHyperCubeDev/DockerNT/issues)가 가장 도움이 됩니다.

| 영역 | 지금 되는 것 |
| --- | --- |
| 실행 방법 | Docker, Linux나 WSL 2에서 직접, 컨테이너 이미지를 받는 클라우드 |
| Windows | Microsoft에서 다운로드, 내 컴퓨터의 Windows에서 가져오기(읽기만), 또는 ISO·ESD·WIM 파일 |
| 바탕 화면 | 아이콘, 배경, 창, 클립보드. 크기와 선명도는 화면에 맞춤 |
| 셸 | 페이지 안의 Windows 11 작업 표시줄과 시작 메뉴(검색, 미리 보기). WinUIonWeb으로 제작 |
| 탭 | 프로그램마다 브라우저 탭, 앱으로 설치 가능 |
| 휴대전화 | 10손가락 멀티 터치, 터치 키보드, 연결·GPU·데이터 사용량을 보여 주는 볼 |
| 파일 | 공유 폴더: 페이지에서 업로드, Windows의 다운로드 폴더에 넣으면 페이지에서 받기 |
| 프로그램 | Microsoft Edge, Google Chrome, 탐색기, 메모장, 작업 관리자, 레지스트리 편집기, `cmd.exe` |
| 32비트 | Windows의 32비트 구성 요소로 실행(자동 준비) |
| 그래픽 | Direct3D 11은 WebGPU로 브라우저 쪽 그래픽 카드, 없으면 프로세서 |
| 소리 | 브라우저에서 재생. 녹음은 무음 |
| 네트워크 | UDP 직접 또는 TURN 중계, 안 되면 TCP. 약한 회선에서는 프레임보다 화질을 먼저 낮춤 |
| 공용 사용 | 암호, 그리고 모두 떠나면 Windows를 되돌리는 공개 모드(기본 꺼짐) |

x64와 32비트 x86 프로그램을 실행합니다. ARM64 프로그램은 실행되지 않습니다.

지원하지 않음: 스토어 앱, 그래픽 카드의 Direct3D 12, 인쇄, 녹음.

**보안 안내.** 파일 권한 같은 Windows 자체의 경계는 내부에서 강제되지 않습니다. 신뢰하지 않는 것은 열지 마세요. 직접 실행하면 프로그램이 내 파일에 접근할 수 있고, Docker에서는 컨테이너 안만 가능합니다. 페이지는 HTTPS로만 공개하세요.

## 설치

x64 프로세서, 메모리 4 GB, 여유 공간 약 15 GB, Windows 11 라이선스가 필요합니다. 가상 머신과 `--privileged`는 필요 없습니다.

1. [릴리스](https://github.com/MCHyperCubeDev/DockerNT/releases)에서 `dockernt-1.0.3-x64.zip`을 받아 압축을 풉니다.
2. Windows에서는 [Docker Desktop](https://www.docker.com/products/docker-desktop/)을 실행하고(또는 관리자로 `wsl --install -d Ubuntu-24.04`) `dockernt.cmd`를 두 번 클릭합니다. 브라우저가 열리고 암호는 창에 표시됩니다.
3. Windows를 가져올 곳을 고르고 Microsoft 약관에 동의합니다. zip과 이미지에는 Windows 파일이 없습니다. 준비되면 바탕 화면이 나타납니다.

Linux(Ubuntu 24.04):

```sh
bash dockernt.sh            # Docker가 실행 중이면 사용
bash dockernt.sh --direct   # Docker 없이
```

Docker만 사용할 때. 실행 후 <http://127.0.0.1:8080>을 엽니다:

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

Altare 같은 클라우드: 이미지 `ghcr.io/mchypercubedev/dockernt:1.0.3`, 포트 `8080`(HTTP와 WebSocket), 데이터 폴더 `/data`(15 GB), 메모리 4 GB, 시작 명령은 비움. `DOCKERNT_PASSWORD`(12자 이상, 숫자만 불가, 서로 다른 문자 6개 이상)와 `TZ`(예: `Asia/Seoul`)를 설정합니다.

[자세한 설치(영어)](../run-x64.md)

## 사용법

탭은 클릭, 길게 누르면 오른쪽 클릭, 한 손가락으로 스크롤, 두 손가락으로 확대합니다. 가장자리의 볼을 열면 프레임 속도, 지연, 화면·소리·입력 경로, 데이터 사용량, GPU 사용 여부, 터치 키보드, 공유 폴더, 전체 화면, 탭 모드, 설정이 있습니다.

다른 명령은 `stop`, `reinstall`, `uninstall`입니다(예: `dockernt.cmd stop`). 업데이트는 새 버전을 기존 폴더에 덮어 풀거나 이미지 태그를 바꿉니다. Windows는 유지됩니다.

## 작동 원리

![dockerNT 구조: 수정하지 않은 프로그램, Windows의 DLL, seccomp로 잡는 시스템 호출, dockerNT의 커널·드라이버·셸, Linux와 브라우저](../images/dockernt-architecture.svg)

- **로딩.** `ntdll.dll`과 프로그램을 매핑하고 Windows가 할 준비를 한 뒤 나머지는 Microsoft 로더에 맡깁니다.
- **시스템 호출.** seccomp 필터가 잡아 dockerNT가 처리합니다. 호출 번호는 시작할 때 DLL에서 읽으므로 특정 빌드에 묶이지 않습니다.
- **프로세스.** Windows 프로세스 하나가 Linux 프로세스 하나입니다. 창 등 공유 객체는 모두가 매핑하는 메모리에 있습니다.
- **셸.** 아이콘과 폴더 창은 Microsoft 코드이고, 작업 표시줄과 시작 메뉴는 dockerNT의 웹 페이지입니다.
- **그래픽.** Direct3D 런타임이 dockerNT의 디스플레이 드라이버를 불러 브라우저의 WebGPU로 그립니다. 없으면 Microsoft의 소프트웨어 렌더러가 그립니다.
- **화면과 소리.** 브라우저는 바뀐 부분을 표시하고 동영상을 직접 디코딩하며 끌고 있는 창을 옮깁니다.

[아키텍처](../architecture.md)

## 문서

- [자세한 설명(영어)](../run-x64.md): 실행 방법, 설정, 문제 해결
- [아키텍처](../architecture.md): 각 부분의 원리
- [개발](../run-x64.md#build): 빌드, 디버그, 테스트
- [로드맵](../webnt-roadmap.md): 완료한 것과 다음 계획
- [버전 기록](https://github.com/MCHyperCubeDev/DockerNT/releases): 버전별 내용
- [PocketNT](../pocketnt.md): dockerNT의 원본 프로젝트

## 클린 룸

dockerNT는 PocketNT의 독자 코드와 우리의 변경으로 이루어지며, 공개 문서, 공개된 구조체 배치, Windows 프로그램의 실행 중 관찰을 바탕으로 작성했습니다. Microsoft의 코드와 파일은 들어 있지 않습니다.

## 감사

Android에서 Windows 프로그램을 실행하는 everettjf의 [PocketNT](https://github.com/everettjf/PocketNT)에 감사합니다. dockerNT는 그 위에 만들어졌습니다.

Furry-Xiyi의 [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb)에 감사합니다. 아크릴을 지원하는 Vue용 WinUI 3 컨트롤(MIT 라이선스)이며 dockerNT의 페이지가 이것으로 만들어졌습니다. 웹 앱을 Windows 11처럼 만들고 싶다면 추천합니다. 별도 눌러 주세요.

## 라이선스

[GPL-3.0](../../LICENSE)과 이름·아이콘에 관한 PocketNT의 [추가 조항](../../ADDITIONAL-TERMS.md). 사용, 연구, 수정, 공유할 수 있으며, 이를 바탕으로 배포하는 것은 같은 라이선스와 소스를 함께 제공해야 합니다. 라이선스는 dockerNT에만 적용되며 Windows와 실행하는 프로그램은 각자의 라이선스를 따릅니다.

### 이름과 아이콘

dockerNT(1.0 이전 이름 WebNT)는 PocketNT의 수정판으로 고유한 이름과 아이콘을 씁니다. PocketNT, Docker, Inc., Microsoft와 무관한 독립 프로젝트입니다. Windows는 Microsoft의 상표입니다.
