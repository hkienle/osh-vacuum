/**
 * Direct downloads of the desktop app, always the newest release: every release also carries the installers under
 * names without the version (.github/workflows/caznicos-release.yml), and GitHub's releases/latest/download/<name>
 * resolves to the newest one. The Apple and Ubuntu marks are from Simple Icons (CC0); the Windows mark is drawn here.
 */
import type { ReactNode } from 'react';
import { Bot, Cpu, HardDrive } from 'lucide-react';
import s from './connect.module.css';

const POINT_ICON = { size: 16, strokeWidth: 1.75, 'aria-hidden': true, className: s.downloadPointIcon } as const;

/** Where the desktop app and the firmware are published. */
export const RELEASES_URL = 'https://github.com/hkienle/osh-vacuum/releases';
const LATEST = `${RELEASES_URL}/latest/download`;

function Mark({ children }: { children: ReactNode }) {
  return (
    <svg className={s.downloadMark} viewBox="0 0 24 24" fill="currentColor" aria-hidden="true" focusable="false">
      {children}
    </svg>
  );
}

const APPLE = (
  <Mark>
    <path d="M12.152 6.896c-.948 0-2.415-1.078-3.96-1.04-2.04.027-3.91 1.183-4.961 3.014-2.117 3.675-.546 9.103 1.519 12.09 1.013 1.454 2.208 3.09 3.792 3.039 1.52-.065 2.09-.987 3.935-.987 1.831 0 2.35.987 3.96.948 1.637-.026 2.676-1.48 3.676-2.948 1.156-1.688 1.636-3.325 1.662-3.415-.039-.013-3.182-1.221-3.22-4.857-.026-3.04 2.48-4.494 2.597-4.559-1.429-2.09-3.623-2.324-4.39-2.376-2-.156-3.675 1.09-4.61 1.09zM15.53 3.83c.843-1.012 1.4-2.427 1.245-3.83-1.207.052-2.662.805-3.532 1.818-.78.896-1.454 2.338-1.273 3.714 1.338.104 2.715-.688 3.559-1.701" />
  </Mark>
);

const WINDOWS = (
  <Mark>
    <path d="M1 1h10.4v10.4H1zm11.6 0H23v10.4H12.6zM1 12.6h10.4V23H1zm11.6 0H23V23H12.6z" />
  </Mark>
);

const UBUNTU = (
  <Mark>
    <path d="M17.61.455a3.41 3.41 0 0 0-3.41 3.41 3.41 3.41 0 0 0 3.41 3.41 3.41 3.41 0 0 0 3.41-3.41 3.41 3.41 0 0 0-3.41-3.41zM12.92.8C8.923.777 5.137 2.941 3.148 6.451a4.5 4.5 0 0 1 .26-.007 4.92 4.92 0 0 1 2.585.737A8.316 8.316 0 0 1 12.688 3.6 4.944 4.944 0 0 1 13.723.834 11.008 11.008 0 0 0 12.92.8zm9.226 4.994a4.915 4.915 0 0 1-1.918 2.246 8.36 8.36 0 0 1-.273 8.303 4.89 4.89 0 0 1 1.632 2.54 11.156 11.156 0 0 0 .559-13.089zM3.41 7.932A3.41 3.41 0 0 0 0 11.342a3.41 3.41 0 0 0 3.41 3.409 3.41 3.41 0 0 0 3.41-3.41 3.41 3.41 0 0 0-3.41-3.41zm2.027 7.866a4.908 4.908 0 0 1-2.915.358 11.1 11.1 0 0 0 7.991 6.698 11.234 11.234 0 0 0 2.422.249 4.879 4.879 0 0 1-.999-2.85 8.484 8.484 0 0 1-.836-.136 8.304 8.304 0 0 1-5.663-4.32zm11.405.928a3.41 3.41 0 0 0-3.41 3.41 3.41 3.41 0 0 0 3.41 3.41 3.41 3.41 0 0 0 3.41-3.41 3.41 3.41 0 0 0-3.41-3.41z" />
  </Mark>
);

const DOWNLOADS = [
  { label: 'macOS', note: 'Apple Silicon', file: 'CaznicOS-macos-arm64.dmg', mark: APPLE },
  { label: 'Windows', note: '64-bit', file: 'CaznicOS-windows-x64-setup.exe', mark: WINDOWS },
  { label: 'Ubuntu', note: '26.04, .deb', file: 'CaznicOS-ubuntu-amd64.deb', mark: UBUNTU },
] as const;

/** Web only: the desktop app for each system, and the release page for firmware files and notes. */
export function Downloads() {
  return (
    <section className={s.downloads} aria-labelledby="downloads-heading">
      <h2 id="downloads-heading" className={s.downloadsTitle}>
        Get the desktop app
      </h2>
      <ul className={s.downloadPoints}>
        <li>
          <Bot {...POINT_ICON} />
          <span>
            <b>Your AI tools build the setup.</b> Claude, Codex, Gemini and other MCP clients connect to the app and can
            do everything it can, live on the device.
          </span>
        </li>
        <li>
          <HardDrive {...POINT_ICON} />
          <span>
            <b>Configurations that last.</b> They are stored on the controller and stay after power-off; export any of
            them as a file to keep a copy.
          </span>
        </li>
        <li>
          <Cpu {...POINT_ICON} />
          <span>
            <b>Firmware built in.</b> Set up a new board over USB, no Chrome needed.
          </span>
        </li>
      </ul>
      <div className={s.downloadRow}>
        {DOWNLOADS.map((d) => (
          <a key={d.file} className={s.download} href={`${LATEST}/${d.file}`} download title={`Download for ${d.label}`}>
            {d.mark}
            <span>{d.label}</span>
            <span className={s.downloadNote}>{d.note}</span>
          </a>
        ))}
      </div>
      <p className={`${s.downloadsMore} muted`}>
        Firmware files and release notes:{' '}
        <a href={RELEASES_URL} target="_blank" rel="noreferrer">
          GitHub Releases
        </a>
      </p>
    </section>
  );
}
