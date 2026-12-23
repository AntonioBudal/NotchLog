// TasksView.js — Tarefas: as que não pertencem a projeto nenhum.
import { onBeforeUnmount, ref } from '/vendor/vue.esm-browser.prod.js';
import { t } from '../api.js';
import TaskList from '../components/TaskList.js';
import { dataLocal, observarDia } from '../dates.js';

export default {
  components: { TaskList },
  setup() {
    const hoje = ref(dataLocal());
    onBeforeUnmount(observarDia(() => { hoje.value = dataLocal(); }));
    return { hoje, t };
  },
  template: `
    <div>
      <h1 tabindex="-1">{{ t('area.tarefas') }}</h1>
      <TaskList :hoje="hoje"></TaskList>
    </div>
  `,
};
