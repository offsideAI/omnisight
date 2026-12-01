/**
 * Listen for map stack changes; returns the remover. Inert without a window
 * (a node build of the catalog).
 * @param {(event: CustomEvent) => void} callback
 * @returns {() => void}
 */
export function subscribeMapStack(callback) {
  globalThis.window?.addEventListener?.(
    'omnisight:map-stack-changed',
    callback,
  );
  return () =>
    globalThis.window?.removeEventListener?.(
      'omnisight:map-stack-changed',
      callback,
    );
}
