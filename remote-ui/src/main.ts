import { mount } from 'svelte';
import './theme.css';
import './themes.generated.css'; // WS-116 b: los cinco temas, generados desde tools/themes/themes.json
import App from './App.svelte';
import { registerShell } from './lib/pwa';

mount(App, { target: document.getElementById('app')! });
void registerShell(navigator);
