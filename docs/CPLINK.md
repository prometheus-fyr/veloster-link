# cplink — 동글 링크 구조 (CarPlay & Android Auto)

*(English: [CPLINK.en.md](CPLINK.en.md))*

CarlinKit CPC200-CCPA 동글을 꽂으면 바로 쓸 수 있게 미리 만든 계층. cpview에 컴파일되어 들어간다.

```
  cpusb   (UWD 유저모드 USB 전송)            app/cplink/cpusb.{c,h}
    │   "UWD1:" 열고 동글 OPEN, 생 bulk IN/OUT (커널 드라이버·USBware 패치 없음)
  cplink  (CarlinKit 프레임 프로토콜)         app/cplink/cplink.{c,h}
    │   16바이트 헤더(magic 0x55AA55AA | len | type | ~type) + 페이로드. CarPlay/AA 공용(모드는 OPEN).
  cpview  (슬롯 앱에 통합)
        on_video -> cppush  : DShow 푸시소스 -> Alchemy H.264 디코더 -> 렌더러(우리 창)
        on_audio -> cpaudio : waveOut 스트리밍 (+ phoenix 소스 확보 grabAudio)
        on_plugged          : 대기화면 <-> 투사 전환
        하드키(ISV 후크) -> cplink_send_command,  터치 -> cplink_send_touch
```

## 흐름
1. `cplink_open()` — UWD1: 열고 동글 OPEN, `CP_OPEN`(해상도/fps/format=5/packetMax=49152/iBox=2/mode=2) 전송, 이어서 `/tmp/screen_dpi`를 `CP_SENDFILE`로 보냄, 하트비트.
2. 링크 스레드가 `cplink_pump()` 반복 — 16바이트 헤더 읽어 magic/~type 검증, 페이로드 수신 후 분기: `CP_VIDEO`(20바이트 서브헤더 뒤 H.264)→on_video, `CP_AUDIO`(12바이트 서브헤더, decodeType→rate/ch)→on_audio, `CP_PLUGGED/UNPLUGGED`→on_plugged. ~2초마다 하트비트.
3. 호스트→박스: `cplink_send_touch`, `cplink_send_command`(siri/mic/미디어·통화 키).

## CarPlay vs Android Auto
전송·프레이밍 동일. 박스가 폰 종류를 자동 감지하며, 헤드유닛 쪽(디코드/렌더/오디오/입력)은 모드와 무관하게 같다.

## scaffold가 아니라 실제 구현 / 첫 연결 때 확인할 2가지
오디오(waveOut)·영상(DShow 푸시소스, `IGraphBuilder::Render`로 디코더 자동 연결)·프로토콜은 실제 구현. 하드웨어 없이 100% 확정 못 하는 건 각각 한 곳에 격리:
1. **cpusb 요청블록 필드 오프셋** (정적 RE값) — 첫 live bulk에서 `\MD\cplink_log.txt`의 `GET_VERSION ok` 뒤 `OPEN/BULK rc`로 확인. GET_VERSION은 되는데 OPEN이 안 되면 오프셋 문제.
2. **디코더가 받는 H.264 미디어타입** — `cppush.c fillMediaType()`. `Render` 결과 + 연결 필터목록 로그로 확인(`cpushtest.exe`로 동글 없이도 가능).

## 로그
USB 있으면 `\MD\cplink_log.txt`, 없으면 영구 플래시 `\Storage Card\cplink_log.txt`(동글 세션). 재부팅 때 USB 있으면 cpview가 `\MD\saved_cplink_log.txt`로 옮긴다. (`\Temp`는 휘발이라 안 씀.)
