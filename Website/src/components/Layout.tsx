import { BookOpen, FileText, Monitor, Moon, PencilRuler, Sun } from 'lucide-react'
import type { ReactNode, SVGProps } from 'react'
import { Link, NavLink } from 'react-router-dom'
import { useTheme, type ThemePreference } from '@/lib/theme'

const GITHUB_URL = 'https://github.com/hkienle/osh-vacuum/'
const DOCS_URL = 'https://hackmd.io/@team-intuity/osh-vacuum-book/%2F%40team-intuity%2Fosh-vacuum-book'

function Github(props: SVGProps<SVGSVGElement>) {
  return (
    <svg
      viewBox="0 0 24 24"
      fill="none"
      stroke="currentColor"
      strokeWidth={2}
      strokeLinecap="round"
      strokeLinejoin="round"
      aria-hidden="true"
      {...props}
    >
      <path d="M15 22v-4a4.8 4.8 0 0 0-1-3.5c3 0 6-2 6-5.5.08-1.25-.27-2.48-1-3.5.28-1.15.28-2.35 0-3.5 0 0-1 0-3 1.5-2.64-.5-5.36-.5-8 0C6 2 5 2 5 2c-.3 1.15-.3 2.35 0 3.5A5.403 5.403 0 0 0 4 9c0 3.5 3 5.5 6 5.5-.39.49-.68 1.05-.85 1.65-.17.6-.22 1.23-.15 1.85v4" />
      <path d="M9 18c-4.51 2-5-2-7-2" />
    </svg>
  )
}

const THEME_ORDER: ThemePreference[] = ['system', 'light', 'dark']
const THEME_META = {
  system: { icon: Monitor, label: 'System theme' },
  light: { icon: Sun, label: 'Light theme' },
  dark: { icon: Moon, label: 'Dark theme' },
} as const

function ThemeToggle() {
  const { preference, setPreference } = useTheme()
  const next = THEME_ORDER[(THEME_ORDER.indexOf(preference) + 1) % THEME_ORDER.length]
  const { icon: Icon, label } = THEME_META[preference]
  return (
    <button
      type="button"
      className="pill px-2.5"
      onClick={() => setPreference(next)}
      aria-label={`${label} — switch to ${THEME_META[next].label.toLowerCase()}`}
      title={label}
    >
      <Icon className="size-4" />
    </button>
  )
}

export function Header({ wide = false }: { wide?: boolean }) {
  return (
    <header
      className={`relative z-10 mx-auto flex w-full items-center justify-between gap-4 px-6 py-6 ${wide ? 'max-w-[1600px]' : 'max-w-6xl'}`}
    >
      <Link to="/" className="flex items-center gap-3 text-foreground" aria-label="caznic build — home">
        <img src="/caznic-logo.svg" alt="" aria-hidden="true" className="h-7 w-auto dark:invert" />
        <span className="hidden h-5 w-px bg-foreground/15 min-[420px]:block" aria-hidden="true" />
        <span className="text-gradient hidden text-xl font-semibold tracking-wide min-[420px]:block">build</span>
      </Link>
      <nav className="flex items-center gap-2 text-sm">
        <NavLink to="/" end className={({ isActive }) => `pill ${isActive ? 'pill-active' : ''}`} aria-label="Guides">
          <BookOpen className="size-4" />
          <span className="hidden sm:inline">Guides</span>
        </NavLink>
        <a href={GITHUB_URL} target="_blank" rel="noreferrer" className="pill" aria-label="GitHub">
          <Github className="size-4" />
          <span className="hidden sm:inline">GitHub</span>
        </a>
        <a href={DOCS_URL} target="_blank" rel="noreferrer" className="pill" aria-label="Docs">
          <FileText className="size-4" />
          <span className="hidden sm:inline">Docs</span>
        </a>
        <ThemeToggle />
      </nav>
    </header>
  )
}

export function Footer() {
  const link = 'text-foreground/60 underline-offset-4 transition hover:text-foreground hover:underline'
  return (
    <footer className="mx-auto mt-24 flex w-full max-w-6xl flex-wrap items-center gap-2 px-6 pb-8 text-sm text-foreground/40">
      <span>© Holger Kienle ·</span>
      <a href="https://creativecommons.org/licenses/by-sa/4.0/" target="_blank" rel="noreferrer" className={link}>
        CC BY-SA 4.0
      </a>
      <span aria-hidden="true">·</span>
      <a href="https://caznic.xyz/impressum" className={link}>
        Legal notice
      </a>
      <span aria-hidden="true">·</span>
      <a href="https://caznic.xyz/datenschutz" className={link}>
        Privacy policy
      </a>
      <span aria-hidden="true">·</span>
      <Link to="/edit" className={`${link} inline-flex items-center gap-1`}>
        <PencilRuler className="size-3.5" /> Editor
      </Link>
    </footer>
  )
}

export function PageShell({ children }: { children: ReactNode }) {
  return (
    <div className="flex min-h-screen flex-col">
      <Header />
      <main className="mx-auto w-full max-w-6xl flex-1 px-6">{children}</main>
      <Footer />
    </div>
  )
}
