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
- USB에 `cpview_off.txt`가 있으면 비활성으로(순정처럼) 있습니다. 킬스위치입니다.
- USB에 `cpview_slot.txt`가 있으면 arm하고 슬롯을 차지합니다.
- 둘 다 없으면 비활성으로 남습니다.

그래서 실험이 잘못되면 USB에 킬 파일을 넣고 재부팅하면 됩니다. 재플래시가 필요 없습니다. 그래도 순정
복구 이미지(`CPVIEW_RECOVER=1`로 빌드)는 늘 준비해 두세요.

> 재플래시는 유닛을 벽돌로 만들 수 있습니다. 먼저 USB 프로브로 동작을 확인하고, 슬롯 앱을 충분히 돌려
> 보고 복구 이미지를 준비한 뒤에 플래시하길 권합니다. 막는 건 아닙니다. 빌드·플래시·실행은 전적으로
> 실행하는 사람 책임이고, 저자는 대상 유닛 밖에서는 확인하지 않았습니다.
