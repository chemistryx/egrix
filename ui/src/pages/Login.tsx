import { useSearchParams } from "react-router";
import { Button } from "@/components/common/Button";
import { Logo } from "@/components/common/Logo";
import "./Login.scss";

const ERRORS: Record<string, string> = {
  "1": "Invalid username or password.",
  "locked": "Too many failed attempts. Try again in 30 seconds.",
};

// 폼은 서버(POST /api/login)로 바로 전송, 성공하면 대시보드로 이동
export function Login() {
  const [params] = useSearchParams();
  const error = ERRORS[params.get("error") ?? ""];

  return (
    <form className="login" method="post" action="/api/login">
      <title>egrix - Sign in</title>
      <h1><Logo height={32} /></h1>
      {error && <p className="error">{error}</p>}

      <label htmlFor="user">Username</label>
      <input id="user" name="user" autoComplete="username" required
             autoFocus />

      <label htmlFor="password">Password</label>
      <input id="password" name="password" type="password"
             autoComplete="current-password" required />

      <Button type="submit" variant="primary">Sign in</Button>
    </form>
  );
}
