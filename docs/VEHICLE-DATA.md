# 차량 정보를 CarPlay로 넘기기 — 주간/야간, GPS, 공조

*(English: [VEHICLE-DATA.en.md](VEHICLE-DATA.en.md))*

유닛이 아는 차량 정보 가운데 무엇을 CarPlay로 넘길 수 있는지 정리한 문서. 유닛 쪽은 순정 프로그램을 리버싱한 결과이고,
동글 쪽은 공개 자료([출처](#출처))를 읽은 결과다. **따로 적지 않은 것은 유닛과 동글에서 아직 확인하지 않았다.**

| 정보 | 유닛에서 읽기 | 동글로 보내기 | 상태 |
|---|---|---|---|
| 주간/야간 | 가능 | 명령 16 / 17 | 구현함. 다음 플래시에 포함 |
| GPS 위치 | 가능해 보임 | 메시지 0x29 | 읽기 프로브만 만듦 |
| 공조 | 가능해 보임 | **자리 없음** | 직접 그리는 방법만 남음 |
| 바깥 온도 | 가능해 보임 | 통로를 찾지 못함 | 조사만 함 |
| 화면 밝기 | — | 필요 없음 | 유닛이 LCD 밝기를 직접 조절함 |
| 볼륨 | — | 필요 없음 | 유닛이 앰프에서 직접 조절함. 폰에도 알리면 이중으로 줄어들 수 있음 |

## 주간/야간
런처(kronos)는 표시 설정이 "자동"일 때 **전조등이 켜져 있고 조도 센서도 어두우면** 야간으로 본다. 주간이나 야간으로 고정하면
그대로 따른다. 키 후크가 같은 기준으로 판정해 cpview에 알린다. phoenix가 보내는 DAY/NIGHT/FOG 메시지는 런처가 쓰지 않으므로
우리도 쓰지 않는다. 동글로 보내는 순서는 [CPLINK](CPLINK.md)에 있다.

## GPS 위치
**유닛.** 측위 프로세스(jupiter)가 GPS 수신기를 읽고 자이로와 속도 펄스로 보정(추측항법, DR)해 공유 메모리에 올린다.
- 이름은 `POSITIONINFO`, 크기는 0x90바이트. 내비게이션이 요청한 뒤에만 갱신된다.
- 비슷한 이름의 `POSITIONDRV`(12바이트)는 주행 펄스용이고 위치가 아니다.
- GPS 포트(COM3)는 jupiter가 쓰고 있으므로 직접 열지 않는다.

| 오프셋 | 형식 | 내용 |
|---|---|---|
| 0x00 | u16 | 1이면 한 번 이상 기록됨 |
| 0x08 / 0x10 | double | GPS 경도 / 위도 (도 × 10⁷) |
| 0x18 / 0x20 | double | GPS 방위(도 × 10) / 속도(m/s × 10) |
| 0x28 ~ 0x40 | double 4개 | DR 경도, 위도, 방위, 속도 (같은 단위) |
| 0x48 | i16 | 고도(m) |
| 0x4a | char | `A` 위치 찾음, `V` 못 찾음 |
| 0x74 ~ 0x7a | u16, u8 5개 | UTC 연, 월, 일, 시, 분, 초 |
| 0x7c / 0x80 | float | HDOP / PDOP |

좌표는 베셀 변환을 거치기 전 값이라 WGS84로 추정한다. `tools/gpsprobe`로 폰과 비교해 확인한다([BUILD](BUILD.md)).

**동글.** 메시지 0x29에 4바이트 길이와 NMEA 문장(GPGGA, GPRMC)을 넣어 1초마다 보낸다. 시작은 명령 18, 끝은 19다. 동글 설정에
`gps`와 `GNSSCapability`(3)가 켜져 있어야 한다. 길이 4바이트를 빼고 보내는 구현도 있어 실제 동글에서 확인해야 한다.

**한계.** 공개된 시험 기록 한 건에서는 위치가 iOS까지 갔지만 폰이 자기 GPS를 골랐다. 폰 GPS가 잘 잡히면 효과가 작을 수 있다.

## 공조
**CarPlay에는 기능이 있다.** iOS 26 이상은 `vehicleStateProtocol`로 차량 상태를 주고받는다.
[carplay-ultra-lite](https://github.com/SafariForest/carplay-ultra-lite-gen5w)는 현대·기아 Gen5W 유닛에 **내장된 CarPlay 수신기**를
후킹해서 이 기능을 쓴다.
1. 수신기 정보에 지원 항목 목록을 넣고, 폰이 제시하면 `enabledFeatures`에 `vehicleStateProtocol`을 넣어 답한다.
2. 폰이 세션 키로 암호화한 데이터 통로를 연다.
3. 온도, 바람, AC, 내기순환, 열선 등을 항목 번호로 등록하고 값이 바뀌면 알린다. 폰에서 누른 조작도 차로 돌아온다.

**순정 동글로는 안 된다.** 막힌 곳이 두 군데다.
- 유닛에서 동글로 가는 메시지에 공조 항목이 없다.
- CarPlay 세션은 동글이 맡는데, iOS 26.5 폰을 연결한 공개 기록에서 폰이 `vehicleStateProtocol`을 제시해도 동글은 `viewAreas`만 켰다.

동글 펌웨어에는 바깥 온도와 주행 가능 거리 경고를 폰에 알리는 기능(`VehicleStatus`)이 있고 `DashboardInfo` 설정으로 켜는 것으로
분석돼 있다. 하지만 유닛이 온도 값을 넣는 통로는 찾지 못했다. 설정 온도, 바람 세기, AC는 여기에도 없다.

**남은 방법**
- **cpview가 CarPlay 화면 위에 직접 그리기.** 가장 현실적이다. phoenix가 공조 값을 공유 메모리 `DatcRcvSharedMemory`에 올리고
  (0x60바이트, 12바이트씩 8칸: u16 프레임 번호, u8 길이, 데이터), 순정 공조 화면(venus)이 이를 읽어 그린다. 각 바이트의 뜻은 아직
  분석하지 않았다. 표시만 되고 조작은 안 된다.
- 동글 펌웨어 개조. 공조 통로를 암호화까지 새로 만들어야 하고 동글이 고장 날 수 있다.
- 동글을 [LIVI](https://github.com/f-io/LIVI) Link로 바꾸고 유닛이 CarPlay를 직접 처리하기. LIVI에는 공조 기능이 있지만 전체를
  WinCE로 옮겨야 해서 매우 크다.

## 출처
- [lvalen91/CPC200-CCPA_resources](https://github.com/lvalen91/CPC200-CCPA_resources) (`e7635b8`): 동글 펌웨어 분석, 메시지 표, 연결 기록
- [lvalen91/carlink](https://github.com/lvalen91/carlink) (`4aaa491`): GPS 전송 구현
- [f-io/LIVI](https://github.com/f-io/LIVI): 공조 기능의 원 구현, GPS 전송의 다른 예
- [SafariForest/carplay-ultra-lite-gen5w](https://github.com/SafariForest/carplay-ultra-lite-gen5w): 내장 수신기에서 공조를 넘기는 예
