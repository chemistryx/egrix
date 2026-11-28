<picture>
<source media="(prefers-color-scheme: dark)" srcset="ui/src/assets/logo/egrix-dark.svg">
<img src="ui/src/assets/logo/egrix.svg" alt="egrix" height="80">
</picture>

> Egress Guard with Reasoning Intelligence against eXfiltration


**LLM 기반 지능형 아웃바운드 트래픽 방어 시스템**


## 기존 도구와의 차별점

| 분류 | 예시 | 한계 |
|---|---|---|
| 방화벽 | iptables, nftables, ufw | 프로세스 구분 없이 IP와 포트로만 판단 |
| 애플리케이션 방화벽 | OpenSnitch, Little Snitch | 연결마다 사람이 직접 허용 여부 판단 |
| 규칙 기반 탐지 | auditd, Falco | 공격 형태마다 규칙 작성 필요 |
| 상용 EDR | - | 설치와 운영 부담, 높은 비용 |

egrix는 프로세스 단위로 연결을 구분하고, 허용 목록에 없는 연결을 LLM이 프로세스 맥락으로 판정해 사람 개입 없이 차단합니다.

별도 런타임이나 관리 서버 없이 C로 작성한 실행 파일 하나로 동작합니다.

## 패키지 구조

```
egrix/
├── Makefile
├── conf/
│   ├── egrixd.conf      데몬 설정 파일
│   └── policy.conf      허용 목록 정책 파일
├── ui/                  대시보드 UI (React)
└── src/
    ├── scan/            /proc에서 TCP 연결과 연결을 보유한 프로세스 정보 수집
    ├── detect/          탐지 규칙과 허용 목록, 판정 캐시 기반 연결 분류
    ├── llm/             cmdline 비밀 정보 마스킹 후 OpenAI API로 판정과 침해 분석 요청
    ├── respond/         프로세스 트리 종료, nft 목적지 차단, 침해 분석 보고서 기록
    ├── core/            스캔 루프와 스레드 간 큐, 이벤트 기록, 로그, 설정, 데몬화 담당
    ├── web/             대시보드 HTTP 서버, API와 실시간 스트림, 로그인
    └── main.c           entrypoint, 옵션 해석과 시작, 종료 순서 관리
```

## 처리 흐름

```mermaid
flowchart LR
    scan["새 연결 감지"] --> detect{"연결 분류"}
    detect -->|탐지 규칙 일치| block["차단"]
    detect -->|허용 목록| pass["통과"]
    detect -->|그 외| llm{"LLM 판정"}
    llm -->|BLOCK| block
    llm -->|ALLOW| pass
    llm -->|REVIEW| review{"사용자 확인"}
    review -->|Block| block
    review -->|Allow| pass
```

탐지 규칙은 리버스 셸처럼 LLM 없이 판단할 수 있는 공격 신호를 다룹니다.

LLM 판정은 같은 연결의 이전 판정이 있으면 재사용합니다. 차단은 프로세스 트리 종료와 nft 목적지 차단으로 이루어집니다.

차단 시마다 종료 직전의 프로세스 정보와 대응 결과는 침해 분석 보고서로 기록되며, LLM이 작성한 사건 요약과 후속 점검 항목이 함께 포함됩니다.

LLM이 판단을 확정하지 못한 연결(REVIEW)은 대시보드에서 직접 허용하거나 차단할 수 있습니다. 결정은 같은 프로그램과 목적지의 이후 연결에도 적용됩니다.

## 요구사항

- Linux, nftables (Ubuntu 24.04 환경에서 테스트 완료)
- root 권한 (프로세스 kill, nft 차단, `/proc` 전체 조회)
- OpenAI API 호출을 위한 인터넷 연결

## 설치

### 의존성 설치

```sh
$ sudo apt update
$ sudo apt install -y build-essential libcurl4-openssl-dev libjson-c-dev nftables
```

### 빌드

저장소 디렉터리에서 `make`를 실행하면 실행 파일 `egrixd`가 생성됩니다.

```sh
$ make
```

대시보드 UI는 `make ui`로 빌드할 수 있습니다. 자세한 내용은 [ui/README.md](ui/README.md)를 참고합니다.

```sh
$ make ui
```

### LLM 연동

OpenAI API 키를 파일로 저장하고, 해당 경로를 `conf/egrixd.conf`의 `api_key_file`에 지정합니다.

키를 읽을 수 없으면 LLM 판정 없이 실행됩니다. (규칙 기반 탐지만 동작)

### 대시보드 계정

`conf/egrixd.conf`의 `web_user`, `web_password`에 대시보드 로그인 계정을 지정합니다. 계정이 없으면 실행되지 않습니다.

## 실행

```sh
$ sudo ./egrixd
$ ./egrixd -m
$ sudo ./egrixd -v
```

| 옵션 | 설명 |
|---|---|
| `-c <설정 파일>` | 설정 파일 경로 지정 (기본 `conf/egrixd.conf`) |
| `-m` | monitor 모드, 판정 결과만 화면에 출력하고 차단하지 않음 (root 불필요) |
| `-v` | verbose 모드 |
| `--version` | 버전 출력 |
| `-h` | 사용법 출력 |

Ctrl+C(SIGINT) 또는 SIGTERM으로 종료할 수 있습니다. 종료 시 nft 차단 규칙(`inet egrix` 테이블)이 삭제됩니다.

백그라운드로 실행하려면 `conf/egrixd.conf`의 `daemon`을 `yes`로 바꿉니다. 이때는 Ctrl+C 대신 아래 명령으로 종료할 수 있습니다.

```sh
$ sudo kill $(cat /run/egrixd.pid)
```

## 대시보드

egrix를 실행하면 `http://127.0.0.1:7749`에서 대시보드를 열 수 있습니다.

| 화면 | 내용 |
|---|---|
| Dashboard | 연결 수와 최근 60분 판정 추이, 확인이 필요한 판정, 위험도 순 연결 |
| Connections | 열린 연결 전체, 판정별 필터와 검색 |
| Events | 판정과 대응 기록, 필터 식으로 검색 |
| Incidents | 차단마다 남긴 침해 분석 보고서, LLM 분석과 프로세스 트리, 대응 결과 |

계정 메뉴에서 영어와 한국어를 전환할 수 있습니다. LLM 판정 이유와 침해 분석도 선택한 언어로 표시됩니다.

REVIEW 연결이 생기면 대시보드에 알림이 뜨고, 알림이나 Connections, Events의 상세 행에서 허용하거나 차단할 수 있습니다. 결정 전까지 해당 프로세스는 일시정지되고, 정해진 시간 안에 결정이 없으면 `conf/egrixd.conf`의 `review_default` 판정이 적용됩니다.

## 설정

- `conf/egrixd.conf`: egrix 데몬 설정 파일
- `conf/policy.conf`: 허용 목록 정책 파일

침해 분석 보고서는 `incident_dir`(기본 `/var/lib/egrix/incidents`)에 사건마다 JSON 파일로 저장되고, 최근 100건이 유지됩니다.

실행 중에 정책 파일을 수정했다면 아래 명령으로 재시작 없이 반영할 수 있습니다.

```sh
$ sudo kill -HUP $(cat /run/egrixd.pid)
```
