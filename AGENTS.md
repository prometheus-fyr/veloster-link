# AGENTS.md — AI 도우미(그리고 사람)를 위한 안내

*(English: [AGENTS.en.md](AGENTS.en.md))*

이 레포는 특정 순정 LG 헤드유닛 한 대에서 네이티브 **CarPlay / Android Auto** 앱을 돌리기 위한
**상호운용 역설계**입니다(대상 유닛은 [`docs/HARDWARE.md`](docs/HARDWARE.md)). 변경을 제안하기 전에
먼저 읽으세요.

## 먼저 읽기
1. [`docs/HARDWARE.md`](docs/HARDWARE.md) — 정확히 어떤 한 대가 대상인지. 이식성 없음.
2. [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — 앱이 런처·오디오·비디오 스택과 공존하는 방식.
3. [`docs/METHODOLOGY.md`](docs/METHODOLOGY.md) — 어떻게 했고 어떻게 확장하는지.
4. [`docs/STATUS.md`](docs/STATUS.md) — 무엇이 검증됐고 무엇이 열려 있는지.

## 구성
- `app/cpview/` — 실사용 앱(슬롯 시민). `tools/` — 독립 테스트 프로브.
- `firmware-tools/` — `upgrade.lgu` 언패킹/리패킹 도구. `docs/` — 문서. `build.bat` — 빌드.

## 문서 규칙
- **한국어가 기본**입니다. 각 문서의 표준 파일(`README.md`, `docs/*.md` 등)은 한국어이고, 영어판은
  `*.en.md`로 둡니다. 새 문서도 같은 방식으로.

## 핵심 원칙
- **안전:** 모든 온유닛 변경은 **페일세이프**여야 합니다 — 기본은 비활성, arm은 USB 파일로만, USB
  **킬스위치**, 순정 **복구 이미지** 상시 준비. 부팅 시 USB arm/kill 체크 없이 런처에 announce하는
  빌드를 플래시하지 마세요. 재플래시는 유닛을 **벽돌**로 만들 수 있으니, 질문을 그렇게 답할 수 있으면
  펌웨어 변경보다 **USB 프로브**를 먼저 쓰세요.
- **저작권 / 프라이버시:** 원작 코드·문서·상호운용 도구는 커밋하되 — **LG 바이너리 자체는 절대 안 됨**:
  펌웨어 이미지(`*.lgu`), 추출 엔트리, `NK.bin`, `Abraham.exe` 금지. 절대 로컬 절대경로를 하드코딩하지
  말 것(환경변수 사용). 리패킹 스크립트·패키지 포맷·키는 소유자 본인 기기와의 상호운용을 위해 포함.
- **범위:** 대상은 한 대의 유닛입니다. 발견값(소스 인덱스, 메시지 번호, 디코더 이름)을 다른 하드웨어로
  일반화하지 말고 다시 확인하세요. 저자는 대상 유닛 외에서는 테스트하지 않았으며, 빌드·플래시·실행은
  전적으로 실행자 본인 책임입니다.

## 빌드 / 배포
`set EVC4=<eVC4 root>` 후 `build.bat`([`docs/BUILD.md`](docs/BUILD.md) 참고). 프로브는 FAT USB(`\MD`로
마운트)에서 유닛의 엔지니어링 파일 탐색기로 실행하고 로그를 `\MD\*.txt`에 씁니다. 실사용 앱은 펌웨어
리패킹(`firmware-tools/`)으로 설치하며, 소유자가 플래시합니다.
