// PlaceholderView.js — estado de espera das áreas cujas telas chegam na spec 009.
import { t } from '../api.js';

export default {
  props: { titulo: { type: String, required: true } },
  setup: () => ({ t }),
  template: `
    <h1 tabindex="-1">{{ titulo }}</h1>
    <p>{{ t('ui.em_espera') }}</p>
  `,
};
