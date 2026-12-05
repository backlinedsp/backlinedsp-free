// Registro del service worker (WS-037 b). Sólo da arranque offline de la cáscara; ver public/sw.js. Un fallo al
// registrar nunca debe molestar: el remoto funciona igual sin él (por HTTP en la LAN el navegador ni lo ofrece).

export interface ServiceWorkerHost {
  serviceWorker?: { register(url: string, options?: { scope?: string }): Promise<unknown> };
}

/** Registra `sw.js` junto a la página. Devuelve `false` si el navegador no admite service workers aquí. */
export async function registerShell(host: ServiceWorkerHost): Promise<boolean> {
  if (!host.serviceWorker) return false;
  try {
    await host.serviceWorker.register('./sw.js', { scope: './' });
    return true;
  } catch {
    return false;
  }
}
