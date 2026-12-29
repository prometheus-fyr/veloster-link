# 현황

[HARDWARE.md](HARDWARE.md)의 유닛에서 검증. "검증"=실제 유닛에서 확인.

## 유닛에서 검증됨
- **슬롯 확보 / 화면** — 차지 / 양보(다른 소스 + 후진 카메라) / 재차지, 800x480, 재부팅·리셋 없음. 안정 부팅, USB 킬스위치(`\MD\cpview_off.txt`).
- **#2 H.264 디코드 경로 (GREEN)** — DShow 푸시소스가 `IGraphBuilder::Render`로 **Alchemy Video Decoder + Renderer**에 연결됨(ReceiveConnection/Render hr=0), `cpushtest`로 동글 없이 확인. 미디어타입 수정 불필요.
- **오디오 라우팅** — phoenix를 SoC/USB-미디어 경로(소스 3)로 전환하면 우리 waveOut이 앰프로 나옴. 포그라운드 재진입마다 재확보 필요.
- **키맵(ISV 후크로 캡처):** 핸들 트랙 이전/다음 = **301 / 302**(리모컨 0x6e, 차단 가능); 음성 = **307**; 전화 = **309**, 통화종료 = **308**; MODE = **303**(소스 전환); 패널(화면 아래) 트랙 = **805a 알림 코드 0x14 / 0x13**(차단 불가). 볼륨(핸들+노브)은 MICOM 처리, 우리한테 안 옴.

## 빌드됨 (컴파일·링크 통과, 온유닛 검증 대기)
한 앱 `cpview`에 전체 경로 링크: `app/cplink/`(cpusb UWD 전송, cplink CarlinKit 프로토콜 CP+AA, cppush DShow 푸시소스, cpaudio waveOut, cplog). 동글 링크는 자동 기동, CarlinKit 꽂으면 연결. `tools/cphook`=`MatMessage.dll` kronos ISV 후크, `tools/isvdeploy` 원탭 설치, `tools/cpushtest` 동글 없이 디코더 확인.

### 키 가로채기 정책 (구현됨)
투사 **세션** 활성(cpview가 named event `cp_vlink` 신호)일 때만, 앱 포그라운드와 무관하게:
- **전화 / 음성 키** → 항상 CarPlay/AA로 전달 + swallow(LG 차단).
- **핸들 트랙 키** → 전달+swallow. **단 차량 BT 재생 중이면**(hyperion 0x50~0x53) 통과시켜 BT가 트랙 제어 유지.
- **패널 트랙**(0x14/0x13) → 네이티브로 둠(알림 경로라 차단 불가 — 설계상).
- **MODE** → 가로채지 않음(소스 전환 유지).

## 남은 것 — 플래시만 (동글 불필요)
최종 빌드(다음 버전 **5.2.19**) 플래시 후 확인: 1) 안정 부팅 / 자동 기동 / 킬스위치; 2) 신 빌드에서 슬롯 차지/양보/재차지; 3) 후진 복귀 수정(후진 전에 떠 있었을 때만 복귀); 4) 백그라운드 오디오(DMB 선택 시 소리, 네비/설정 가도 유지, 라디오/USB엔 양보); 5) 로그 오프로드(`\Storage Card` 로그 → 다음 USB 부팅 때 `\MD\saved_*.txt`); 6) **주행 중 영상 차단** — **[RE로 해소, 상세: [DRIVING-LOCKOUT](DRIVING-LOCKOUT.md)]** 리버싱 결과 **앱 레벨**로 확인: 시스템은 주행/주차를 *알림*만 보내고(`MSG_Driving`/`MSG_Parking`), 블랭크는 순정 DMB 앱(`typhon`)이 자기 DShow 영상을 직접 끄는 것(`NxDisableVideo`). 판정 기준은 기어가 아니라 **차속 펄스 + 사이드브레이크 신호**(phoenix, 기어 입력 없음; 후진만 전용 신호). cpview는 그 앱을 대체하므로 이 차단도 함께 빠질 것으로 예상(우회 목적 아님, 실차 미확인). → **남은 건 온유닛 확인뿐**: 차단이 실제로 빠지는지 확인해 문서에 반영. 운전자가 아닌 동승자가 확인할 것.

## 남은 것 — 동글 (CarlinKit, 미도착)
6) #1 UWD 전송(cpusb GET_VERSION ok → OPEN/BULK rc = 요청블록 오프셋, `cplink_log`); 7) 세션 종단(연결→`cp_vlink` set, 실제 H.264 화면 표시, waveOut 오디오, 터치 투사); 8) **swallow 실검증** — 세션 활성 상태에서 음성/전화/핸들트랙에 LG가 안 끼어드는지(★미검증); 9) 키코드 VERIFY(309→전화/308→종료/301·302→트랙/307→Siri 실제 동작); 10) BT 양보(BT 재생 중 핸들 트랙이 CarPlay 아닌 BT로).
