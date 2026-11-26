// 로그인 실패 후 돌아온 주소("?error=1", "?error=locked")에 맞는 문구 표시
const ERRORS = {
  "1": "Invalid username or password.",
  "locked": "Too many failed attempts. Try again in 30 seconds.",
};

const code = new URLSearchParams(location.search).get("error");
if (code in ERRORS) {
  const box = document.getElementById("error");
  box.textContent = ERRORS[code];
  box.hidden = false;
}
