# 개발 환경과 빌드

*(English: [BUILD.en.md](BUILD.en.md))*

## 툴체인
앱은 Windows CE MIPS32 바이너리입니다. 오래된 Microsoft eMbedded Visual C++ 4.0(SP2) 커맨드라인
컴파일러로 MIPSII용으로 빌드합니다(`clmips.exe`, `link.exe`, CE 4.2 MIPSII Standard SDK). CE 4.2 사용자
바이너리는 유닛의 CE 6.0에서 하위 호환으로 돌아갑니다.

툴체인은 여기 넣지 않았습니다. eVC4 SP2를 설치하거나 커맨드라인 조각만 꺼내서 이렇게 맞추세요.
- `clmips.exe`, `link.exe`를 `%EVC4%\bin` 아래에.
- MIPSII SDK 헤더와 libs를 `%EVC4%\sdk\Include\MIPSII`와 `%EVC4%\sdk\Lib\MIPSII` 아래에.

그다음 빌드가 그곳을 보게 합니다.
```bat
set EVC4=C:\path\to\evc4
build.bat
```
산출물은 실사용 앱이 `app\cpview\out\`에(`cpview_typhon.exe`가 슬롯 시민, `cpview.exe`가 수동·진단용),
프로브가 `tools\*\out\`에 나옵니다.

### 동글 드라이버 시험 (`cpusbd.dll`)
커널 드라이버라서 잘못되면 유닛이 멈출 수 있습니다. 그때는 전원을 껐다 켜면 됩니다. 플래시나 레지스트리에는 쓰지 않습니다.
주행 중에는 하지 마세요.
1. `app/cpusbd/out/cpusbd.dll`과 `tools/cpusbtest/out/cpusbtest.exe`를 USB의 한 폴더에 넣고 파일 탐색기에서
   `cpusbtest.exe`를 실행합니다. 스택을 읽어 본 다음(1단계) 스택에 등록합니다(2단계). 동글은 필요 없습니다.
2. `BOTH STEPS OK`가 나오면 성공입니다. 끝나면 전원을 껐다 켜세요. 로그는 USB의 `cpusbtest_log.txt`에 있습니다.

동글과 주고받는 일은 앱이 합니다.

### 마이크 확인 (`mictest.exe`)
Siri와 통화에 쓸 유닛 마이크가 녹음되는지 동글과 플래시 없이 확인합니다.
1. `tools/mictest/out/mictest.exe`를 USB에 넣고 파일 탐색기에서 실행합니다.
2. `SPEAK NOW`가 나오는 5초 동안 평소처럼 말합니다.
3. 결과가 나오고 10초 뒤 저절로 끝납니다. 화면을 누르면 바로 끝납니다.
4. USB의 `mictest.wav`를 들어 보고 `mictest_log.txt`를 확인합니다. 목소리가 녹음된 파일이니 남에게 줄 때는 로그만 주세요.

### 차량 위치 읽기 (`gpsprobe.exe`)
유닛이 내비게이션에 주는 위치를 읽습니다. GPS 포트도 설정도 건드리지 않습니다. 유닛은 내비가 요청해야 위치를 올리므로, 지도가
없어 내비가 요청하지 않으면 3초 뒤 프로브가 대신 요청하고 끝날 때 취소합니다. 하늘이 보이는 곳에 세워 두고 하세요.
1. `tools/gpsprobe/out/gpsprobe.exe`를 USB에 넣고 파일 탐색기에서 실행합니다. 5분 뒤 저절로 끝나고, 화면을 누르면 바로 끝납니다.
2. `POSITION FOUND`가 나오면 화면의 위도·경도를 폰 지도와 비교합니다. 로그는 USB의 `gpsprobe_log.txt`에 있습니다. 폰 나침반과
   비교하기 쉽게 도·분·초로도 보여 줍니다. 로그에는 정확한 위치가 남으니 남에게 주지 마세요.

### 소프트웨어 디코더 (`cpdec.dll`)
디코더는 GNU C와 MIPS32 어셈블리라 eVC4로는 빌드할 수 없습니다. 그래서 별도 DLL로 만듭니다. `mipsel` 타깃이 있는
clang과 python3가 필요합니다(WSL이나 Debian/Ubuntu라면 `apt install clang`).
```bash
bash app/cpdec/build.sh                    # -> app/cpdec/out/cpdec.dll
python3 tools/cpdectest/make_clips.py      # 테스트 클립 (ffmpeg + libx264)
bash app/cpdec/test.sh                     # PC에서 ffmpeg와 비트 단위 비교
```
유닛에서 재기: `cpdectest.exe`, `cpdec_t.dll`(이름만 바꾼 `cpdec.dll`. 같은 이름이면 CE가 앱이 쓰는 것을 다시 준다), `tools/cpdectest/out/`의 `.h264`·`.sum`을 USB의 한 폴더에 넣고 파일
탐색기에서 `cpdectest.exe`를 실행합니다. 결과는 화면과 `\MD\cplink_log.txt`에 나옵니다. `sum ok`면 정확하고,
`ms/picture`(decode + colour + copy)가 33보다 넉넉히 작아야 초당 30장이 됩니다.

60fps 시험: `tools/itetest/out/itetest.exe`, `cpdec_t.dll`, `make_demo.py`가 만드는 `e1_30_800`·`e2_60_800`의 `.h264`를 한 폴더에 넣고 실행합니다.
1분쯤 걸립니다. 후방 카메라가 같은 회로를 쓰므로 **시험 중에는 후진 기어를 넣지 마세요.** 결과 그림은 `\MD\ite_*.bmp`로 남습니다.

후진 시험: 위 시험이 잘 됐을 때만 `tools/reartest/out/reartest.exe`를 같은 폴더에 넣고 실행합니다. **차를 세우고 브레이크를 밟은 채로** 화면 아래
노란 안내에 따라 R에 5초쯤 두었다가 P로 돌립니다. 1단계(1번)는 회로를 쓰지 않고 카메라가 켜지는 시간만 재고, 2단계(5번)는 60fps 영상을
트는 중에 같은 것을 합니다. 1단계에서 여유가 100ms보다 짧으면 2단계는 하지 않습니다. 결과는 화면과 `\MD\cplink_log.txt`에 나옵니다.

앱에 넣기: `build.bat`이 `cpdec.dll`, `cpusbd.dll`, 키 후크 `MatMessage.dll`을 `cpview_typhon.exe` 안에 넣습니다. 앱이 켜질 때 `\Storage Card`에
풀어 놓으므로 USB로 따로 옮길 것이 없습니다. 디코더를 고쳤다면 `build.sh` 다음에 `build.bat`을 다시 돌리세요.

### 컴파일러 플래그와 이유
`/D UNDER_CE=0x420 /D _WIN32_WCE=0x420 ... /D MIPSII /D UNICODE`, 링크는 `/SUBSYSTEM:WINDOWSCE,4.20
/MACHINE:MIPS /ENTRY:WinMainCRTStartup`, libs는 `coredll.lib corelibc.lib`입니다(`cpvid`의 DirectShow는
`ole32.lib oleaut32.lib uuid.lib`도 씁니다). 이 SDK에서 겪은 것들:
- `CoInitializeEx(COINIT_MULTITHREADED)`를 쓰세요. CE의 최소 COM은 STA를 거부하고, 그냥
  `CoInitialize` 임포트가 없습니다.
- C에서 `<dshow.h>`는 피하고, `<objbase.h> <strmif.h> <control.h>`를 `#define COBJMACROS`와 같이 넣은
  뒤 GUID를 로컬로 선언하세요.
- `CreateFont` 대신 `CreateFontIndirect`를 쓰세요. `WM_NC*` 마우스·페인트 메시지는 없습니다. 윈도가
  `WM_LBUTTONDBLCLK`를 받으려면 `CS_DBLCLKS`가 필요합니다.

## 유닛에 올리기
평범한 FAT USB가 `\MD`로 붙습니다. 유닛은 엔지니어링 메뉴로 파일 탐색기를 엽니다.

프로브(`tools/`)는 펌웨어를 안 건드립니다.
1. `cpvid.exe`(와 테스트 자산)을 USB 루트에 복사합니다.
2. 유닛의 엔지니어링 파일 탐색기에서 실행합니다.
3. 로그를 `\MD\*.txt`에 씁니다. 전원을 끄고 USB를 빼서 로그를 읽습니다.

실사용 앱(`app/cpview`)은 펌웨어로 설치합니다([SLOT-TAKEOVER](SLOT-TAKEOVER.md)와
[`../firmware-tools/`](../firmware-tools)). `cpview_typhon.exe`를 빌드하고, 안 쓰는 DMB 소스 앱이
`cpview`가 되도록 펌웨어를 리패킹한 뒤 플래시합니다. 앱은 페일세이프입니다.
- USB 루트에 `cpview_off.txt`가 있으면 전부 멈춥니다. 슬롯도 차지하지 않고, USB 드라이버도 올리지 않고, 동글에도
  접속하지 않습니다. 켜진 뒤에 이 USB를 꽂으면 동글 연결만 멈추고, 나머지는 재부팅해야 멈춥니다.
- 킬 파일이 없으면 USB를 확인한 뒤(USB가 없으면 5초 뒤) 스스로 시작합니다. 켜는 파일은 없습니다.
- USB가 5초보다 늦게 붙으면 킬 파일을 제때 못 봅니다(38초 걸린 적이 있음). 그때는 동글 연결만 멈추고 이미 올라간 USB
  드라이버는 남습니다. 멈추지 않는 문제라면 USB를 꽂은 채 유닛만 다시 켜 보세요.
- 키 후크 `\Storage Card\ISV\MatMessage.dll`은 패키지에도 들어 있습니다. 런처는 이 파일이 있으면 `ISV On`과 상관없이 부팅 때
  불러오므로(`ISV On`은 `ISVAgentKronos.exe` 실행 여부만 정함) 유닛이 켜져 있는 동안에는 지우거나 바꿀 수 없습니다(오류 32).
  플래시할 때는 런처가 먼저 종료되어 덮어쓸 수 있습니다. 유닛에서 플래시해 확인했습니다.
- USB 스택에 등록하다가 유닛이 멈추면, 다음 부팅에서는 드라이버를 한 번 건너뜁니다.

로그: 동글을 꽂고 쓰는 동안에는 `\Storage Card`에 쌓이고 부팅해도 지워지지 않습니다. USB를 꽂고 켜거나 켜진 상태에서
동글을 USB로 바꿔 꽂으면, 10초쯤 뒤 USB의 `saved_cpview_log.txt`(앱)와 `saved_cplink_log.txt`(동글)로 옮깁니다. USB에 제대로
적혔는지 읽어서 확인한 뒤에만 원본을 지웁니다. 킬 파일이 있어도 옮깁니다.

그래서 실험이 잘못되면 USB에 킬 파일을 넣고 재부팅하면 됩니다. 재플래시가 필요 없습니다. 그래도 순정
복구 이미지(`CPVIEW_RECOVER=1`로 빌드)는 늘 준비해 두세요.

> 재플래시는 유닛을 벽돌로 만들 수 있습니다. 먼저 USB 프로브로 동작을 확인하고, 슬롯 앱을 충분히 돌려
> 보고 복구 이미지를 준비한 뒤에 플래시하길 권합니다. 막는 건 아닙니다. 빌드·플래시·실행은 전적으로
> 실행하는 사람 책임이고, 저자는 대상 유닛 밖에서는 확인하지 않았습니다.
