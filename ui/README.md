# egrix ui

egrix 대시보드 UI입니다.

## 패키지 구조

```
ui/
├── index.html
├── vite.config.ts
└── src/
    ├── pages/           페이지 (Dashboard, Connections, Events, Incidents, Login)
    ├── layouts/         공통 레이아웃
    ├── components/      컴포넌트
    ├── stores/          실시간 스트림, 연결 목록, 알림 상태
    ├── hooks/           공통 훅
    ├── i18n/            영어, 한국어 문구
    ├── lib/             API 요청, 포맷 변환, 통계
    ├── types/           API 응답 타입
    └── styles/          스타일
```

## 개발

### 요구사항

- Node.js 20.19 이상 또는 22.12 이상, npm

### 빌드

저장소 디렉터리에서 `make ui`로 빌드할 수 있습니다. 빌드 결과는 `ui/dist`에 생성됩니다.

```sh
$ make ui
```

### 개발 서버

`npm run dev`로 개발 서버를 실행할 수 있습니다. `/api` 요청은 `127.0.0.1:7749`의 egrixd로 전달됩니다.

```sh
$ cd ui
$ npm ci
$ npm run dev
```
