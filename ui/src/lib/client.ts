import type { ApiResult } from "@/types/api";

export const LOGIN_PATH = "/login";

type Params = Record<string, string | number | undefined>;

interface Options {
  params?: Params;
  signal?: AbortSignal;
}

export class ApiError extends Error {
  status: number;

  constructor(message: string, status: number) {
    super(message);
    this.status = status;
  }
}

// 빈 값은 쿼리 문자열에서 제외
export function withQuery(path: string, params: Params = {}): string {
  const query = new URLSearchParams();
  for (const [key, value] of Object.entries(params)) {
    if (value !== undefined && value !== "")
      query.set(key, String(value));
  }
  const text = query.toString();
  return text === "" ? path : `${path}?${text}`;
}

// 성공하면 data 반환, 401이면 로그인 화면으로 이동
async function request<T>(url: string, init: RequestInit): Promise<T> {
  const res = await fetch(url, init);
  if (res.status === 401) {
    location.assign(LOGIN_PATH);
    throw new ApiError("Unauthorized", 401);
  }
  const body: ApiResult<T> = await res.json();
  if (!body.status)
    throw new ApiError(body.error, res.status);
  return body.data;
}

export const api = {
  get<T>(path: string, { params, signal }: Options = {}): Promise<T> {
    return request<T>(withQuery(path, params), { signal });
  },

  post<T>(path: string, form: Record<string, string>): Promise<T> {
    return request<T>(path, {
      method: "POST",
      body: new URLSearchParams(form),
    });
  },
};
