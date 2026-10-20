import { useLayoutEffect, useRef, type TextareaHTMLAttributes } from 'react'

export function AutoTextarea({ className = '', value, ...props }: TextareaHTMLAttributes<HTMLTextAreaElement>) {
  const ref = useRef<HTMLTextAreaElement>(null)

  useLayoutEffect(() => {
    const el = ref.current
    if (!el) return
    el.style.height = 'auto'
    el.style.height = `${el.scrollHeight + 2}px`
  }, [value])

  return <textarea ref={ref} rows={1} value={value} className={`input resize-none overflow-hidden ${className}`} {...props} />
}
