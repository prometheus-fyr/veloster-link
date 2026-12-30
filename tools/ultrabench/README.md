# ultrabench — 책상에서 CarPlay Ultra 시험하기

> **폐기 (2026-12-30).** 이 브랜치는 `main`에 병합하지 않는다. 순정 유닛에는 공조를 조작할 길이 없고(통신 칩 펌웨어 해독 결과), 표시만이라면
> 차의 기본 공조 화면으로 충분해서 그만뒀다. 조사 기록으로만 남긴다. 동글, 아이폰, 실차에서는 시험하지 않았다.

*(English: [README.en.md](README.en.md))*

[OCBM](https://github.com/lvalen91/ocbm)을 넣은 동글을 윈도우 PC에 꽂고, 아이폰의 CarPlay 화면과 공조 표시를 창에서 확인하는
프로그램. 차는 필요 없다. 공조 값은 우리 차와 같은 형식으로 만들어 보낸다([설계](../../docs/CLIMATE-BRIDGE.md)).

**상태: 가짜 동글로만 시험했다.** 진짜 동글과 아이폰에서는 아직 돌려 보지 않았다.

## 준비
1. Rust, git, [ffmpeg](https://ffmpeg.org)
2. `bash setup.sh` — OCBM과 LIVI에서 필요한 파일만 받는다(레포에는 넣지 않음)
3. `cargo build --release`
4. 동글은 OCBM이 깔려 있어야 한다. 윈도우에서는 [Zadig](https://zadig.akeo.ie)로 `1314:2d00` 장치에 WinUSB 드라이버를 한 번 넣는다.

## 실행
```
cargo run --release                 일반 CarPlay + 하단 공조
cargo run --release -- --ultra      CarPlay Ultra 요청
cargo run --release -- --ultra --size 1280x720
```
Ultra를 처음 시험할 때는 폰의 설정 > 일반 > CarPlay에서 이 차를 지우고 다시 페어링한다. iOS 26 이상, 인터넷 연결이 필요하다.

| 키 | 동작 | | 키 | 동작 |
|---|---|---|---|---|
| ↑ ↓ | 온도 | | A | AUTO |
| ← → | 바람 | | C | A/C |
| M | 풍향 | | O | 켜기/끄기 |
| 마우스 | 터치 | | K | 화면 새로 받기 |

확인할 것: 창에 화면이 나오는지, 제목에 `climate connected`가 뜨는지, 온도를 바꾸면 CarPlay 화면의 숫자가 바뀌는지, `--ultra`에서
공조·라디오 앱과 테마가 나오는지. 결과는 `ultrabench.log`에도 남는다. 소리와 마이크는 없다. 폰에서 바꾼 온도는 차의 값으로 되돌린다.

## 동글 없이 시험
```
cargo run --release --bin fakebox -- clip.h264
cargo run --release -- --ultra --tcp 127.0.0.1:9900
```

Based on LIVI by Lasse Heitgres (https://github.com/f-io/LIVI)
