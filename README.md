# veloster-link

*(English: [README.en.md](README.en.md))*

2014 현대 벨로스터(1.6 GDI 가솔린, PYL 트림, 오토, 내비게이션)의 순정 LG 내비게이션 헤드유닛에서 무선
CarPlay와 Android Auto를 쓰려는 프로젝트입니다. 라즈베리파이나 별도 보드 없이 CarlinKit CPC200-CCPA
무선 동글을 바로 구동하는 네이티브 헤드유닛 앱으로 만듭니다.

앱은 이 차에서 안 쓰는 순정 소스 슬롯을 하나 차지해 CarPlay/AA 화면을 그리고, 동글과 영상·오디오·터치를
주고받습니다.

<img src="docs/images/carplay.jpg" alt="벨로스터 순정 헤드유닛에 뜬 CarPlay 홈 화면" width="640">

*실제 차에서 순정 헤드유닛에 띄운 CarPlay.*

### 지금 되는 것
2027-01-01, 실제 차에서 아이폰으로 확인했습니다.

| 항목 | 상태 |
|------|------|
| 유선 CarPlay | 됨 |
| 무선 CarPlay | 됨 |
| 음악 재생 | 됨 |
| 유닛의 다른 앱으로 갔다가 돌아오기 | 됨 |
| Android Auto | **폰으로 시험하지 않음.** 필요한 영상 디코더와 동글 설정은 넣었지만 PC 시험만 했습니다. |

v28에서 바꾼 것(더 빠른 연결, 유선 연결 버튼, 다시 켠 차량 위치 전송)은 PC 시험만 했고 차에서는 아직 확인하지 않았습니다. 통화, Siri 등
남은 확인 항목은 [`docs/STATUS.md`](docs/STATUS.md)에 있습니다.

### 다른 차량에서도 작동할까요?
그대로는 작동하지 않을 가능성이 높습니다. 제 기기에서만 테스트했고, 같은 차종이라도 지역과 트림에 따라 하드웨어와
펌웨어가 다를 수 있습니다. 예를 들어 USB 드라이버는 제가 사용하는 것과 정확히 같은 펌웨어 빌드에서만 실행을 허용합니다.
아마 본인 기기의 펌웨어를 분석하는 것부터 시작해야 할 테니, 바로 설치할 수 있는 완성품보다는 참고 자료로 봐 주세요.
**제가 만든 빌드를 다른 기기에 플래싱하지 마세요. 기기가 벽돌 상태가 될 수 있습니다.**

### 왜 DMB 슬롯인가
차지 대상으로 DMB(지상파 모바일 TV) 소스를 골랐습니다. 저자가 DMB를 안 보고, 한국은 지상파 DMB가
머지않아 종료될 예정이라 이 차에선 사실상 노는 슬롯이기 때문입니다. 다만 어느 슬롯이 노는 슬롯인지는
지역과 시장, 트림마다 다릅니다. DMB가 아직 쓰이는 곳이라면 DMB는 건드리지 말고, 그 시장에서 안 쓰는
다른 소스(위성 라디오 같은)를 고르면 됩니다. 어느 쪽이든 그 유닛에서 직접 확인해야 합니다.

> ⚠️ 이 프로젝트는 유닛 한 대만 대상으로 합니다. [`docs/HARDWARE.md`](docs/HARDWARE.md)에 적힌 바로 그
> 차와 헤드유닛에서만 개발하고 확인했습니다. 펌웨어 구조와 IPC 동작, 오디오 라우팅, 디코딩 지원은
> 유닛·트림·지역·펌웨어 버전마다 다르고, 그 밖의 어떤 유닛에서도 테스트하지 않았습니다. 이식성은
> 보장하지 않으며, 펌웨어를 잘못 플래시하면 유닛이 영구히 벽돌이 될 수 있습니다. 아래 법적 고지와 안전을
> 보세요.

## 구성
| 경로 | 내용 |
|------|------|
| [`app/cpview/`](app/cpview) | 실사용 앱. CarPlay/AA 대기 화면과 순정 소스-슬롯 시민 노릇(차지·양보·재차지, USB 킬스위치로 안전). |
| [`app/cplink/`](app/cplink) | 동글 링크. CarlinKit 프로토콜, 영상 큐, waveOut 오디오. cpview에 함께 링크됩니다. |
| [`app/cpdec/`](app/cpdec) | 소프트웨어 H.264 디코더 DLL(`cpdec.dll`). 디코더 본체는 아래 `third_party/`에서 가져왔습니다. |
| [`app/cpusbd/`](app/cpusbd) | 동글용 USB 커널 드라이버(`cpusbd.dll`, `CPD1:`). 유닛에서 실제 동글로 확인했습니다. |
| [`third_party/`](third_party) | 다른 프로젝트에서 가져온 코드(원 라이선스 유지). |
| [`tools/cpdectest/`](tools/cpdectest) | 테스트 프로브. 소프트웨어 디코더가 유닛에서 정확하고 충분히 빠른지 동글 없이 잽니다. |
| [`tools/itetest/`](tools/itetest) | 테스트 프로브. 색 변환과 확대를 칩의 하드웨어에 맡겨 60fps가 되는지 동글 없이 잽니다. |
| [`tools/reartest/`](tools/reartest) | 테스트 프로브. 그 하드웨어를 함께 쓰는 후방 카메라에 제때 비켜 주는지 후진 기어로 확인합니다. |
| [`tools/cpusbtest/`](tools/cpusbtest) | 테스트 프로브. 동글 드라이버를 플래시 없이 단계별로 시험합니다. |
| [`tools/cpvid/`](tools/cpvid) | 테스트 프로브. 온유닛 H.264 디코드·렌더를 확인하고 어떤 디코더·렌더러를 쓰는지 보고합니다. |
| [`tools/audiotest/`](tools/audiotest) | 테스트 프로브. 활성 소스를 바꿔가며 톤을 재생해, 우리 PCM이 앰프로 가는 소스를 찾습니다. |
| [`tools/donglepc/`](tools/donglepc) | PC용. 앱의 연결 코드로 동글을 Windows PC에서 시험합니다. |
| [`tools/cpcap/`](tools/cpcap) | PC용. 앱이 남긴 원본 캡처를 읽어 시간순으로 보여 주고 그림·소리·동글 로그를 꺼냅니다. |
| [`tools/pcmtest/`](tools/pcmtest) | 테스트 프로브. 동글 없이 앱의 소리 출력(`cpaudio`)으로 형식별 삐 소리를 내고, 두 소리가 함께 나오는지 봅니다. |
| [`tools/mictest/`](tools/mictest) | 테스트 프로브. 유닛 마이크 녹음을 동글 없이 확인합니다. |
| [`tools/usbprobe/`](tools/usbprobe) | 테스트 프로브. USB 스택과 DirectShow, 실행 프로세스를 읽기 전용으로 덤프합니다. |
| [`tools/gpsprobe/`](tools/gpsprobe) | 테스트 프로브. 유닛이 내비게이션에 주는 차량 위치를 읽기 전용으로 보여 줍니다. |
| [`firmware-tools/`](firmware-tools) | `upgrade.lgu` 언패킹·리패킹 도구. 앱을 설치하는 방법이고, 상호운용을 위해 패키지 포맷과 키를 넣었습니다. |
| [`docs/`](docs) | 하드웨어 정보, 아키텍처, 슬롯 차지 방법, 개발환경, 방법론, 현황. |
| `build.bat` | eVC4(MIPSII) 툴체인으로 전체 빌드. |

실사용 코드(`app/`)와 테스트·진단 코드(`tools/`)는 일부러 나눠 뒀습니다.

## 빌드와 배포
[`docs/BUILD.md`](docs/BUILD.md)를 보세요. eVC4 MIPSII 툴체인을 맞추고 `build.bat`을 돌린 뒤, 프로브
`.exe`를 FAT USB에 복사해 유닛의 엔지니어링 파일 탐색기에서 실행합니다. 실사용 앱은 펌웨어를
리패킹해서(`firmware-tools/`) 설치합니다.

## 동작 원리와 이어서 작업하기
런처 계약과 오디오 라우팅, 디코딩, 입력은 [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)에, 어떻게
역설계했고 어떻게 넓혀 가는지는 [`docs/METHODOLOGY.md`](docs/METHODOLOGY.md)에 있습니다(AI 도우미와 같이
따라갈 수 있게 썼습니다). 지금 상태는 [`docs/STATUS.md`](docs/STATUS.md)에 적어 뒀습니다.

## 이 레포에 담지 않는 것
저작권 문제를 피하려고 원작 코드와 문서, 상호운용 도구만 담습니다. LG 바이너리는 넣지 않습니다.

- LG 펌웨어 이미지(`*.lgu`)나 추출한 펌웨어 엔트리, `NK.bin`, `Abraham.exe`는 없습니다. 리패킹 도구는
  이것들을 본인 유닛에서 직접 꺼내 넣도록 돼 있습니다(경로는 환경변수로 지정,
  [`firmware-tools/README.md`](firmware-tools/README.md)).
- `upgrade.lgu`의 패키지 포맷과 키, 리패킹 스크립트는 넣었습니다. 같은 유닛 차주를 위한 상호운용
  정보이고 LG 소프트웨어가 아닙니다.
- 저자의 이전 프로토타입에 있던 동글 프로토콜과 프로젝션 스택은 다른 레포에 있고, 여기엔 아이디어만
  가져왔습니다.

## 법적 고지와 안전
저자 본인 소유의 차와 헤드유닛을 두고 하는 수리할 권리(right-to-repair) 연구입니다. LG 소프트웨어는
재배포하지 않고, 여기서의 역설계는 본인 기기와의 상호운용을 위한 것입니다.

이 프로젝트는 [`docs/HARDWARE.md`](docs/HARDWARE.md)의 유닛 한 대에서만 개발하고 확인했으며, 다른
유닛이나 트림, 지역, 펌웨어 버전에서는 테스트하지 않았습니다. 동작이나 이식성은 보장하지 않습니다.
펌웨어를 고치고 다시 플래시하고 실행하는 일을 막지는 않습니다. 다만 그건 전적으로 실행하는 사람
책임입니다. 저자는 대상 유닛 밖에서 확인한 적이 없고, 잘못되면 유닛이 영구히 벽돌이 될 수 있습니다.
보증은 없습니다.

## 왜 게시자가 Prometheus인가
가벼운 이야기 하나. 이 헤드유닛의 순정 소프트웨어는 죄다 그리스 신 이름을 달고 있습니다 — 런처이자
소스 중재자 `kronos`, 오디오 브리지 `phoenix`, DMB 앱 `typhon`, 거기에 `hyperion`·`pleiades`·`gaia`·
`hermes`까지. 신화에서 크로노스는 티탄들의 왕이자, 자식들이 쥔 것을 삼켜 버리는 문지기입니다. 이
유닛에서도 `kronos`는 똑같이 소스 슬롯을 틀어쥐고 무엇을 띄울지 정하는 문지기죠.

프로메테우스는 그 신들에게서 불을 훔쳐 인간에게 건넨 티탄입니다. 이 프로젝트가 하는 일이 꼭 그겁니다 —
문지기(`kronos`)가 잠가 둔 슬롯 하나를 되찾아, 원래라면 못 쓰던 능력(무선 CarPlay/AA)을 차주 손에
쥐여 줍니다. 그래서 게시자 이름을 **Prometheus**로 두었습니다. 불을 건네주되, 그 불로 무엇을 할지는
받은 사람 몫이라는 뜻도 함께 담아서요(위 법적 고지와 안전 참고).

## 라이선스
Copyright (C) 2026 Prometheus

이 프로젝트는 [GNU General Public License v3.0](LICENSE)(GPL-3.0)으로 배포합니다. 자유롭게 쓰고 고치고
재배포할 수 있지만, 고친 버전을 배포할 때는 소스도 같은 라이선스로 공개해야 합니다. 보증은 없습니다.

## 스페셜 땡스
- [aaview-ce](https://github.com/TheSecondPath/aaview-ce) — 이 프로젝트는 aaview-ce에서 영감을 받았습니다.
  aaview-ce를 보고 개발을 시작했고, 개념적으로도 많이 참고했습니다. 감사합니다.
- [window-ce-mips-carplay-starter](https://github.com/cluth17/window-ce-mips-carplay-starter) (cluth17과 기여자들, MIT) — 이 유닛의 하드웨어 디코더는
  CarPlay 영상(High 프로파일, 8×8 변환)을 못 풉니다. 그 문제를 먼저 밝혀내고 해결한 프로젝트입니다. 감사합니다.
  - 가져온 코드(커밋 `6f0e70c`, [`third_party/wince-carplay-starter/`](third_party/wince-carplay-starter)에 MIT
    라이선스와 함께 원본 그대로): 소프트웨어 H.264 디코더(`h264sw`, MIPS 어셈블리 포함), RGB565 변환(`yuv565`),
    체크섬과 PC용 비교 도구, clang 결과물을 CE용 DLL로 묶는 링커 `celd.py`, PC용 에뮬레이터 `cerun.py`,
    coredll 번호표.
  - 참고한 내용(코드는 새로 썼습니다): CPC200-CCPA의 연결 순서와 타이밍, 하트비트, 오디오 알림과 포맷 번호,
    키프레임 요청, x264 테스트 클립 설정, USB 스택에 드라이버를 붙여야 한다는
    점과 레지스트리 없이 실행 중에 올릴 수 있다는 점(드라이버 자체는 새로 만들었습니다).
- [mib1-high-carplay-androidauto](https://github.com/Gadzhovski/mib1-high-carplay-androidauto) (GPL-3.0),
  [FastCarPlay](https://github.com/niellun/FastCarPlay) (GPL-3.0), [carlink](https://github.com/lvalen91/carlink) — 동글이 Android 폰을
  받게 하는 설정(`android_work_mode`)과 보내는 시점을 참고했습니다(코드는 새로 썼습니다). 감사합니다.
