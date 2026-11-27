import { Outlet } from "react-router";
import "./AuthLayout.scss";

export function AuthLayout() {
  return (
    <div className="auth-layout">
      <Outlet />
    </div>
  );
}
