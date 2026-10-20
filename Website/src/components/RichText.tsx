import type { ReactNode } from 'react'

const TOKEN = /(\*\*[^*]+\*\*|\*[^*]+\*|`[^`]+`|\[[^\]]+\]\([^)\s]+\))/g

function safeHref(href: string): string | null {
  return /^(https?:\/\/|\/|#|mailto:)/i.test(href) ? href : null
}

/** Renders a tiny, safe subset of Markdown: **bold**, *italic*, `code` and [links](url). */
export function RichText({ text }: { text: string }) {
  const lines = text.split('\n')
  return (
    <>
      {lines.map((line, li) => (
        <span key={li}>
          {li > 0 && <br />}
          {line.split(TOKEN).map((part, i): ReactNode => {
            if (!part) return null
            if (part.startsWith('**') && part.endsWith('**') && part.length > 4)
              return <strong key={i} className="font-semibold text-foreground">{part.slice(2, -2)}</strong>
            if (part.startsWith('`') && part.endsWith('`') && part.length > 2)
              return (
                <code key={i} className="rounded bg-muted px-1 py-0.5 font-mono text-[0.85em]">
                  {part.slice(1, -1)}
                </code>
              )
            const link = /^\[([^\]]+)\]\(([^)\s]+)\)$/.exec(part)
            if (link) {
              const href = safeHref(link[2])
              if (!href) return link[1]
              const external = /^https?:/i.test(href)
              return (
                <a
                  key={i}
                  href={href}
                  className="text-neon underline-offset-4 hover:underline"
                  {...(external ? { target: '_blank', rel: 'noreferrer' } : {})}
                >
                  {link[1]}
                </a>
              )
            }
            if (part.startsWith('*') && part.endsWith('*') && part.length > 2)
              return <em key={i}>{part.slice(1, -1)}</em>
            return part
          })}
        </span>
      ))}
    </>
  )
}
