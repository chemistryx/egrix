/**
 * UI 언어 (영어, 한국어)
 * 선택한 언어는 localStorage에 저장, 처음 방문하면 브라우저 언어로 설정
 */

import { create } from "zustand";
import { en, type MessageKey } from "./en";
import { ko } from "./ko";

export type Lang = "en" | "ko";
export type { MessageKey };
export type Params = Record<string, string | number>;
export type Translate = (key: MessageKey, params?: Params) => string;

const STORAGE_KEY = "egrix.lang";
const MESSAGES: Record<Lang, Record<MessageKey, string>> = { en, ko };

interface LangState {
  lang: Lang;
  setLang: (lang: Lang) => void;
}

export const useLang = create<LangState>((set) => ({
  lang: initialLang(),
  setLang: (lang) => {
    localStorage.setItem(STORAGE_KEY, lang);
    document.documentElement.lang = lang;
    set({ lang });
  },
}));

document.documentElement.lang = useLang.getState().lang;

// 문구의 {이름} 자리를 params 값으로 채움, 없는 키는 키 이름 그대로 반환
export function translate(lang: Lang, key: MessageKey,
                          params?: Params): string {
  let text: string = MESSAGES[lang][key] ?? key;
  for (const [name, value] of Object.entries(params ?? {}))
    text = text.replaceAll(`{${name}}`, String(value));
  return text;
}

export function isMessageKey(key: string): key is MessageKey {
  return key in en;
}

export function useTranslation(): Translate {
  const lang = useLang((s) => s.lang);
  return (key, params) => translate(lang, key, params);
}

// 서버가 두 언어로 준 값 중 현재 언어 값 반환 (한국어가 비어 있으면 영어 값)
export function localized(lang: Lang, en: string | undefined,
                          ko: string | undefined): string {
  return (lang === "ko" && ko) || en || "";
}

function initialLang(): Lang {
  const saved = localStorage.getItem(STORAGE_KEY);
  if (saved === "en" || saved === "ko")
    return saved;
  return navigator.language.toLowerCase().startsWith("ko") ? "ko" : "en";
}
