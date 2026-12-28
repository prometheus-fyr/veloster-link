# 현황

[HARDWARE.md](HARDWARE.md)의 유닛에서 검증. "검증"=실제 유닛에서 확인.

## 유닛에서 검증됨
- **슬롯 확보 / 화면.** cpview가 inert로 부팅→자동 arm→READY 알림, 런처가 소스 순서에 편입. (옛)DMB 소스 선택 시 우리 화면이 뜨고 **차지 / 양보(다른 소스·후진 카메라) / 재차지 모두 동작**, 재부팅·리셋 없음. 800x480.
- **안정 부팅.** READY-only 알림이 정답. USB 킬스위치(`\MD\cpview_off.txt`)로 복구 가능.
- **온유닛 H.264 디코드.** DShow 그래프가 MP4/H.264를 **Alchemy** HW 디코더+렌더러로 렌더(MPEG-TS/MPEG-1 컨테이너는 미지원 → 생 H.264 투입).
- **오디오 라우팅.** phoenix에 활성 소스를 SoC/USB-미디어 경로로 바꾸라 명령하면 우리 waveOut PCM이 앰프로 나옴(소스 3/8/10에서 들림, 3 사용). 포그라운드 재진입마다 재확보 필요.
- **입력 모델.** 하드키(볼륨·트랙·전화·음성·MODE)는 시스템이 중앙 처리하고 포그라운드 앱에 키 메시지로 안 옴 — 런처의 **ISV 후크**(phoenix REMOCON)를 통해서만 포그라운드 앱에 오고, 그걸로 가로챌 수도 있음. 앱은 터치를 받음.

## 통합 빌드 (컴파일·링크 통과, 온유닛 검증 대기)
`cpview`가 동글 경로 전체를 한 앱으로 링크:
- `app/cplink/` — `cpusb`(UWD 유저모드 USB), `cplink`(CarlinKit 프로토콜, CarPlay+AA), `cppush`(DShow 푸시소스 → `IGraphBuilder::Render`로 Alchemy 디코더 연결), `cpaudio`(waveOut), `cplog`(USB 있을 때 로그, 없으면 영구 `\Storage Card`에 쌓고 다음 부팅 때 USB로 옮김).
- 링크 스레드는 자동 기동, CarlinKit 동글 꽂으면 연결(USB 파일 불필요).
- 하드키: `tools/cphook`가 kronos ISV 후크 `MatMessage.dll` 빌드, `tools/isvdeploy`가 원탭 설치. `tools/cpushtest`는 동글 없이 디코더 미디어타입 확인.

## 미해결 / 대기
- **동글 종단 테스트**(동글 필요). 첫 연결 때 확인할 2가지, 각각 한 곳에 격리: (1) cpusb 요청블록 오프셋(`cpusb.c`); (2) 디코더 H.264 미디어타입(`cppush.c fillMediaType`, 대부분 Render가 자동 협상). `cplink_log.txt`로 어느 쪽인지 바로 특정됨.
- **하드키 → CarPlay 배선.** 키코드 맵을 먼저 캡처(ISV 후크 로그)한 뒤 cpview에 `WM_APP+0x20` 핸들러+매핑 추가해 재플래시. cplink.h의 미디어/통화 키코드는 VERIFY 표시 placeholder.
