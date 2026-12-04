/**
 * Calls into the Rust side. Rust commands fail with a plain string; it is wrapped in an Error so the app shows the
 * message like any other failure.
 */
import { invoke, type InvokeArgs } from '@tauri-apps/api/core';

export async function call<T = void>(command: string, args?: InvokeArgs): Promise<T> {
  try {
    return await invoke<T>(command, args);
  } catch (error) {
    throw error instanceof Error ? error : new Error(String(error));
  }
}
