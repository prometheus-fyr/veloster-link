# firmware-tools — LG `upgrade.lgu` 언패킹 / 리패킹

*(English: [README.en.md](README.en.md))*

헤드유닛 펌웨어 패키지를 풀고, (쓰지 않는) 공장 소스 슬롯 애플리케이션을 `cpview` 바이너리로 바꾼 뒤
다시 패킹하는 도구입니다. 앱 설치 방식이며, [`../docs/SLOT-TAKEOVER.md`](../docs/SLOT-TAKEOVER.md)
참고.

## ⚠️ 먼저 읽기
- **LG 바이너리는 포함하지 않습니다.** 펌웨어 이미지(`upgrade.lgu`)와 LG 업데이터 바이너리
  (`Abraham.exe`, 키스트림 공급원)는 레포에 **없습니다** — 본인 유닛에서 직접 꺼내 넣으세요. 여기엔
  **포맷, 키, 이 스크립트들**만 있으며, 같은 유닛 소유자를 위한 상호운용 정보입니다.
- **잘못된 패키지를 플래시하면 유닛이 영구적으로 벽돌이 될 수 있습니다.** `cpview`를 페일세이프(USB
  킬스위치) 구성으로 빌드하고 순정 복구 이미지를 준비하세요. 이는 금지가 아니라 — 빌드·플래시·실행은
  전적으로 **실행자 본인 책임**이며, 저자는 대상 유닛 외에서는 검증하지 않았습니다.

## 패키지 포맷
- 바깥 레이어: 파일 본문(오프셋 `0x400`부터) 위에 1024바이트 **XOR 키스트림**(`Abraham.exe`에서 복원).
- 안쪽 레이어: 표준 **ZIP**, 엔트리는 **ZipCrypto**로 암호화.
- 무결성: 본문(`0x400..EOF`)의 **CRC32**를 헤더 `0x18`에 저장. MD5·RSA 서명 없음 — 그래서 올바로
  재계산한 CRC32면 통과합니다.
- 버전 문자열(UTF-16LE)은 헤더 `0x260`.

## 파일
| 파일 | 역할 |
|------|------|
| `lgu_repack.py` | 코어 라이브러리: 키스트림 로드, XOR, ZipCrypto, ZIP 접근, 중앙 디렉터리 매핑, `repack()`. |
| `unpack.py` | `.lgu`의 모든 엔트리를 폴더로 추출. |
| `build_nomap.py` | 프로젝트 리패킹 드라이버: DMB 슬롯 앱을 `cpview`로 바꿔 패키지 재구성, 덩치 큰 맵 데이터 제거, 버전 상향, CRC32 재계산. |

## 경로는 환경변수로 설정(로컬 절대경로 하드코딩 없음)
| 변수 | 의미 | 기본값 |
|------|------|--------|
| `LGU_ABRAHAM` | `Abraham.exe` 경로(키스트림 공급원) | `Abraham.exe` |
| `LGU_IN` | 입력 `upgrade.lgu` | `upgrade.lgu` |
| `LGU_OUT` | 출력 패키지 | `upgrade_517_nomap.lgu` |
| `LGU_OUT_RECOVER` | `CPVIEW_RECOVER=1`일 때 출력(순정 DMB 복구 이미지) | `upgrade_515_recover.lgu` |
| `LGU_EXTRACTED` | 드라이버가 재사용할 추출 펌웨어 자산 폴더 | `../firmware-extracted` |
| `CPVIEW_TYPHON` | 설치할, 빌드된 `cpview_typhon.exe` | `../app/cpview/out/cpview_typhon.exe` |

## 사용법
```sh
# 1) 언패킹(순정 패키지 살펴보기)
LGU_ABRAHAM=/path/Abraham.exe python unpack.py /path/upgrade.lgu ./firmware-extracted

# 2) 먼저 cpview 빌드(../build.bat), 그다음 리패킹
LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py          # 드라이런(검증)
LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py --write  # LGU_OUT 생성

# 복구 이미지(순정 DMB 앱 유지, 버전만 상향)
CPVIEW_RECOVER=1 LGU_ABRAHAM=/path/Abraham.exe LGU_IN=/path/upgrade.lgu python build_nomap.py --write
```
추출한 (신뢰할 수 없는) 펌웨어를 가리킬 때는 그 트리에서 엉뚱한 모듈을 import하지 않도록 Python을
`-I`로 실행하세요.
