import { useSearchParams } from "react-router";
import { Button } from "@/components/common/Button";
import { Logo } from "@/components/common/Logo";
import { useTranslation, type MessageKey } from "@/i18n";
import "./Login.scss";

const ERRORS: Record<string, MessageKey> = {
  "1": "login.invalid",
  "locked": "login.locked",
};

// 폼은 서버(POST /api/login)로 바로 전송, 성공하면 대시보드로 이동
export function Login() {
  const [params] = useSearchParams();
  const t = useTranslation();
  const error = ERRORS[params.get("error") ?? ""];

  return (
    <form className="login" method="post" action="/api/login">
      <title>{`${t("login.title")} | egrix`}</title>
      <h1><Logo height={32} /></h1>
      {error && <p className="error">{t(error)}</p>}

      <label htmlFor="user">{t("login.username")}</label>
      <input id="user" name="user" autoComplete="username" required
             autoFocus />

      <label htmlFor="password">{t("login.password")}</label>
      <input id="password" name="password" type="password"
             autoComplete="current-password" required />

      <Button type="submit" variant="primary">{t("login.submit")}</Button>
    </form>
  );
}
