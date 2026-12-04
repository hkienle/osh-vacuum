/**
 * Drivers (PLAN §5, §9.5): an opened driver file or code package to check, test and install; the drivers on the device
 * (bundled with the firmware or installed); the Qwiic devices the firmware drives natively (no file); and drivers from
 * this app's library that this device does not have yet. Simple mode names maker and origin instead of ids, and leaves
 * driver files (load, export) to Expert mode. Custom blocks (code packages, M23) carry a "custom" mark; their module's
 * size and where it runs are Expert details.
 */
import { useState } from 'react';
import { Download, Trash, Upload } from 'lucide-react';
import s from './device.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import type { DriverListItem } from '../../protocol/messages';
import { useExpert, useQuery } from '../hooks';
import { Badge, Button, EmptyState, IconButton } from '../components';
import { DriverDraft, type DriverFile } from './DriverDraft';
import { CustomMark } from '../editor/CategoryGlyph';
import { formatBytes } from '../../device/package';

const ICON = { size: 14, strokeWidth: 1.5 };

export function DriversTab() {
  const [file, setFile] = useState<(DriverFile & { opened: number }) | null>(null);

  const openFile = async () => {
    const result = await act('drivers.open_file', {});
    if (result?.opened) setFile({ json: result.json, id: result.id, version: result.version, name: result.name, opened: Date.now() });
  };

  return (
    <>
      {file && <DriverDraft key={file.opened} file={file} onClose={() => setFile(null)} />}
      <DeviceDrivers onOpenFile={() => void openFile()} />
      <NativeDevices />
      <LibraryDrivers />
    </>
  );
}

function DeviceDrivers({ onOpenFile }: { onOpenFile(): void }) {
  const drivers = useStore((st) => st.catalog.drivers);
  const expert = useExpert();
  const sorted = [...drivers].sort((a, b) => Number(b.source === 'installed') - Number(a.source === 'installed') || a.name.localeCompare(b.name));
  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">On the device</h3>
        {expert && (
          <Button size="s" onClick={onOpenFile}>
            <Upload {...ICON} /> Load driver or package
          </Button>
        )}
      </div>
      {sorted.length === 0 ? (
        <EmptyState text="No drivers on the device." />
      ) : (
        <ul className={s.list}>
          {sorted.map((d) => (
            <DeviceDriverRow key={d.id} driver={d} />
          ))}
        </ul>
      )}
    </section>
  );
}

const ORIGIN = { bundled: 'comes with the firmware', installed: 'installed' } as const;

/** Simple mode's detail line: maker, version and where the driver came from, all in words. */
function plainDetail(vendor: string | undefined, version: string | undefined, origin: string): string {
  return [vendor, version && `version ${version}`, origin].filter(Boolean).join(' · ');
}

/** Expert detail of a code package: where it runs and, for WebAssembly, the module's size. */
function codeDetail(code: 'wasm' | 'native', bytes: number | undefined): string {
  return code === 'native' ? 'native code' : `wasm${bytes ? ` ${formatBytes(bytes)}` : ''}`;
}

/** The maker a driver's descriptor names (Sensirion, NXP, …). */
function useVendor(type: string): string | undefined {
  return useStore((st) => st.catalog.index.get(type)?.driver?.vendor);
}

function DeviceDriverRow({ driver }: { driver: DriverListItem }) {
  const removable = driver.source === 'installed';
  const expert = useExpert();
  const vendor = useVendor(`drv:${driver.id}`);
  return (
    <li className={s.row}>
      <div className={s.rowMain}>
        <div className={s.rowTitle}>
          <span className={s.rowName}>{driver.name}</span>
          {driver.code && <CustomMark />}
          {driver.in_use && (
            <Badge tone="ok" dot>
              in use
            </Badge>
          )}
        </div>
        {expert ? (
          <span className={`${s.rowDetail} ${s.mono}`}>
            drv:{driver.id} · {driver.version} · {driver.source}
            {driver.code ? ` · ${codeDetail(driver.code, driver.bytes)}` : ''}
          </span>
        ) : (
          <span className={s.rowDetail}>{plainDetail(vendor, driver.version, ORIGIN[driver.source])}</span>
        )}
      </div>
      <div className={s.rowActions}>
        {expert && <IconButton label="Export file" icon={<Download {...ICON} />} onClick={() => void act('drivers.export', { id: driver.id })} />}
        {removable && (
          <IconButton
            label={driver.in_use ? 'In use by a configuration' : 'Remove'}
            icon={<Trash {...ICON} />}
            disabled={driver.in_use}
            onClick={() => void act('drivers.remove', { id: driver.id })}
          />
        )}
      </div>
    </li>
  );
}

/** Qwiic devices with a driver compiled into the firmware (the RGB matrix): listed so nobody looks for a file. */
function NativeDevices() {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const native = catalog.moduleTypes.filter((d) => d.source !== 'driver');
  if (native.length === 0) return null;
  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">Built into the firmware</h3>
      </div>
      <ul className={s.list}>
        {native.map((d) => (
          <li key={d.type} className={s.row}>
            <div className={s.rowMain}>
              <span className={s.rowName}>{d.name}</span>
              {expert ? (
                <span className={`${s.rowDetail} ${s.mono}`}>
                  {d.type} · {d.driver?.version} · firmware
                </span>
              ) : (
                <span className={s.rowDetail}>{plainDetail(d.driver?.vendor, undefined, 'part of the firmware')}</span>
              )}
            </div>
          </li>
        ))}
      </ul>
    </section>
  );
}

/** Drivers installed from this app before (on any device), offered for this one. Hidden when there are none. */
function LibraryDrivers() {
  const onDevice = useStore((st) => st.catalog.drivers);
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const list = useQuery('drivers.list', {}, onDevice);
  // The device's module types say which drivers it has, also where its driver list is incomplete.
  const versionOnDevice = (id: string): string | undefined => onDevice.find((d) => d.id === id)?.version ?? catalog.get(`drv:${id}`)?.driver?.version;
  const missing = (list.data?.library ?? []).filter((l) => versionOnDevice(l.id) !== l.version);
  if (missing.length === 0) return null;

  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">In this app</h3>
      </div>
      <p className={s.note}>Drivers you installed from this app before, ready for this device.</p>
      <ul className={s.list}>
        {missing.map((l) => {
          const other = versionOnDevice(l.id);
          return (
            <li key={l.id} className={s.row}>
              <div className={s.rowMain}>
                <div className={s.rowTitle}>
                  <span className={s.rowName}>{l.name}</span>
                  {l.code && <CustomMark />}
                </div>
                {expert ? (
                  <span className={`${s.rowDetail} ${s.mono}`}>
                    drv:{l.id} · {l.version}
                    {l.package ? ` · wasm ${formatBytes(l.package.bytes)}` : ''}
                    {other ? ` · ${other} on the device` : ''}
                  </span>
                ) : (
                  <span className={s.rowDetail}>
                    {plainDetail(undefined, l.version, other ? `the device has version ${other}` : 'not on the device yet')}
                  </span>
                )}
              </div>
              <div className={s.rowActions}>
                <Button size="s" onClick={() => void act('drivers.install', { id: l.id, force: Boolean(other) })}>
                  {other ? 'Replace' : 'Install'}
                </Button>
              </div>
            </li>
          );
        })}
      </ul>
    </section>
  );
}
