# AGENTS.md — AI 도우미와 사람을 위한 안내

*(English: [AGENTS.en.md](AGENTS.en.md))*

이 레포는 순정 LG 헤드유닛 한 대에서 네이티브 CarPlay/Android Auto 앱을 돌리려는 상호운용 역설계입니다
(대상 유닛은 [`docs/HARDWARE.md`](docs/HARDWARE.md)). 변경을 제안하기 전에 먼저 읽어 주세요.

## 먼저 읽기
1. [`docs/HARDWARE.md`](docs/HARDWARE.md) — 대상이 정확히 어떤 한 대인지. 이식성은 없습니다.
2. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — 앱이 런처, 오디오, 비디오 스택과 어떻게 같이 사는지.
3. [`docs/METHODOLOGY.md`](docs/METHODOLOGY.md) — 어떻게 했고 어떻게 넓히는지.
4. [`docs/STATUS.md`](docs/STATUS.md) — 무엇을 확인했고 무엇이 남았는지.

## 구성
- `app/cpview/`는 실사용 앱(슬롯 시민), `app/cplink/`는 동글 링크, `app/cpdec/`는 SW 디코더 DLL, `app/cpusbd/`는 동글용 커널 드라이버, `tools/`는 독립 테스트 프로브,
  `third_party/`는 원 라이선스를 유지한 외부 코드입니다(고치지 말고 감싸서 쓰세요).
- `firmware-tools/`는 `upgrade.lgu` 언패킹·리패킹 도구, `docs/`는 문서, `build.bat`은 빌드입니다.

## 문서 규칙
한국어가 기본입니다. 문서마다 표준 파일(`README.md`, `docs/*.md` 등)은 한국어로 두고, 영어판은 옆에
`*.en.md`로 둡니다. 새 문서도 이렇게 씁니다.

## 핵심 원칙
- 안전. 유닛에 올리는 변경은 모두 페일세이프여야 합니다. 킬스위치는 USB의 `cpview_off.txt` 하나이고
  무엇보다 먼저 확인합니다. arm 파일은 없습니다(동글이 하나뿐인 USB 포트를 차지하므로). 순정 복구 이미지를 늘 준비해
  둡니다. 킬 파일을 확인하기 전에 런처에 announce하거나 USB 드라이버를 올리는 빌드는 플래시하지 마세요. 재플래시는 유닛을 벽돌로 만들 수 있으니, USB 프로브로 답할 수
  있는 질문이라면 펌웨어를 고치기 전에 프로브부터 쓰세요.
- 저작권과 프라이버시. 원작 코드와 문서, 상호운용 도구는 커밋하되 LG 바이너리는 넣지 마세요. 펌웨어
  이미지(`*.lgu`), 추출 엔트리, `NK.bin`, `Abraham.exe`는 금지입니다. 로컬 절대경로는 하드코딩하지 말고
  환경변수를 쓰세요. 리패킹 스크립트와 패키지 포맷, 키는 차주 본인 기기와의 상호운용을 위해 넣습니다.
- 범위. 대상은 유닛 한 대입니다. 소스 인덱스나 메시지 번호, 디코더 이름 같은 값을 다른 하드웨어로
  일반화하지 말고 다시 구하세요. 저자는 대상 유닛 밖에서는 테스트하지 않았고, 빌드·플래시·실행은
  실행하는 사람 책임입니다.

## 빌드와 배포
`set EVC4=<eVC4 root>` 뒤에 `build.bat`을 돌립니다([`docs/BUILD.md`](docs/BUILD.md)). 프로브는 FAT
USB(`\MD`로 마운트)에서 유닛의 엔지니어링 파일 탐색기로 실행하고 로그를 `\MD\*.txt`에 씁니다. 실사용
앱은 펌웨어를 리패킹해(`firmware-tools/`) 설치하고, 플래시는 차주가 합니다.
