# 개발 환경 & 빌드

*(English: [BUILD.en.md](BUILD.en.md))*

## 툴체인
앱은 Windows CE **MIPS32** 바이너리로, 레거시 Microsoft **eMbedded Visual C++ 4.0(SP2)** 커맨드라인
컴파일러(MIPSII용 `clmips.exe` + `link.exe` + CE 4.2 MIPSII "Standard SDK")로 빌드합니다. CE 4.2
사용자 바이너리는 유닛의 CE 6.0에서 하위 호환으로 돌아갑니다.

툴체인은 여기 **동봉하지 않습니다.** eVC4 SP2를 설치(또는 커맨드라인 조각을 추출)해서 다음이 되도록
맞추세요:
- `clmips.exe`, `link.exe` 가 `%EVC4%\bin` 아래
- MIPSII SDK 헤더/libs 가 `%EVC4%\sdk\Include\MIPSII`, `%EVC4%\sdk\Lib\MIPSII` 아래

그다음 빌드가 그곳을 보게 합니다:
```bat
set EVC4=C:\path\to\evc4
build.bat
```
산출물: 실사용 앱 `app\cpview\out\`(`cpview_typhon.exe` = 슬롯 시민, `cpview.exe` = 수동/진단용),
프로브 `tools\*\out\`.

### 컴파일러 플래그 (이유)
`/D UNDER_CE=0x420 /D _WIN32_WCE=0x420 ... /D MIPSII /D UNICODE`, 링크
`/SUBSYSTEM:WINDOWSCE,4.20 /MACHINE:MIPS /ENTRY:WinMainCRTStartup`, libs `coredll.lib corelibc.lib`
(`cpvid`의 DirectShow는 `ole32.lib oleaut32.lib uuid.lib`도 필요). 이 SDK에서 배운 점:
- `CoInitializeEx(COINIT_MULTITHREADED)`를 쓸 것 — CE의 최소 COM은 STA를 거부하고, 평범한
  `CoInitialize` 임포트가 없습니다.
- C에서 `<dshow.h>`를 피하고 `<objbase.h> <strmif.h> <control.h>`를 `#define COBJMACROS`와 함께
  인클루드한 뒤 GUID를 로컬로 선언.
- `CreateFontIndirect`를 쓸 것(`CreateFont` 없음); `WM_NC*` 마우스/페인트 메시지가 없음; 윈도가
  `WM_LBUTTONDBLCLK`를 받으려면 `CS_DBLCLKS`가 필요.

## 유닛에 배포
평범한 FAT USB가 `\MD`로 마운트됩니다. 유닛은 엔지니어링 메뉴로 파일 탐색기를 엽니다.

**프로브(`tools/`)** — 펌웨어 변경 없음:
1. `cpvid.exe`(와 테스트 자산)을 USB 루트에 복사.
2. 유닛의 엔지니어링 파일 탐색기에서 실행.
3. 로그를 `\MD\*.txt`에 씀; 전원 끄고 USB 빼서 로그 읽기.

**실사용 앱(`app/cpview`)** — 펌웨어 설치([SLOT-TAKEOVER](SLOT-TAKEOVER.md)와
[`../firmware-tools/`](../firmware-tools) 참고): `cpview_typhon.exe`를 빌드하고, 쓰지 않는 DMB 소스
앱이 `cpview`가 되도록 펌웨어를 리패킹한 뒤 플래시. 앱은 페일세이프입니다:
- USB에 `cpview_off.txt` → 비활성 유지(순정처럼) — **킬스위치**;
- USB에 `cpview_slot.txt` → arm하고 슬롯 차지;
- 둘 다 없음 → 비활성 유지.

그래서 잘못된 실험은 USB에 킬 파일을 넣고 재부팅하면 되돌아갑니다 — 재플래시 불필요. 그래도 순정
**복구 이미지**(`CPVIEW_RECOVER=1`로 빌드)는 늘 준비해 두세요.

> 재플래시는 유닛을 벽돌로 만들 수 있습니다. 먼저 USB 프로브로 동작을 확인하고, 슬롯 앱을 충분히
> 돌려 보고 복구 이미지를 준비한 뒤에 플래시하길 권합니다. 이는 금지가 아니라 — 빌드·플래시·실행은
> 전적으로 실행자 본인 책임이며, 저자는 대상 유닛 외에서는 검증하지 않았습니다.
