for (const group of document.querySelectorAll('[data-tabs]')) {
  const tablist = group.querySelector('[role="tablist"]');
  const tabs = [...tablist.querySelectorAll('[role="tab"]')];
  const panels = tabs.map(tab => document.getElementById(tab.getAttribute('aria-controls')));
  const vertical = tablist.getAttribute('aria-orientation') === 'vertical';
  const previousKey = vertical ? 'ArrowUp' : 'ArrowLeft';
  const nextKey = vertical ? 'ArrowDown' : 'ArrowRight';

  function selectTab(selected) {
    tabs.forEach((tab, index) => {
      const active = index === selected;
      tab.setAttribute('aria-selected', String(active));
      tab.tabIndex = active ? 0 : -1;
      panels[index].hidden = !active;
    });
  }

  tabs.forEach((tab, index) => {
    const panel = panels[index];
    panel.setAttribute('role', 'tabpanel');
    panel.setAttribute('aria-labelledby', tab.id);
    panel.tabIndex = 0;
    tab.addEventListener('click', () => selectTab(index));
    tab.addEventListener('keydown', event => {
      const next = {
        [previousKey]: (index + tabs.length - 1) % tabs.length,
        [nextKey]: (index + 1) % tabs.length,
        Home: 0,
        End: tabs.length - 1,
      }[event.key];
      if (!Number.isInteger(next)) return;
      event.preventDefault();
      selectTab(next);
      tabs[next].focus();
    });
  });

  selectTab(0);
  tablist.hidden = false;
}

const filters = document.querySelector('.filters');
const templates = [...document.querySelectorAll('.template')];
const templateCount = document.getElementById('template-count');
const filterButtons = filters.querySelectorAll('[data-filter]');

for (const button of filterButtons) {
  button.addEventListener('click', () => {
    const category = button.dataset.filter;
    for (const option of filterButtons) {
      option.setAttribute('aria-pressed', String(option === button));
    }
    let count = 0;
    for (const template of templates) {
      template.hidden = category !== '全部' && category !== template.dataset.category;
      if (!template.hidden) count++;
    }
    templateCount.textContent = category + '，共 ' + count + ' 个模板';
  });
}
filters.hidden = false;

if (navigator.clipboard?.writeText) {
  const copyButton = document.querySelector('[data-copy]');
  const copyStatus = document.querySelector('.copy-status');
  copyButton.closest('.copy-row').hidden = false;

  copyButton.addEventListener('click', async () => {
    const command = document.getElementById(copyButton.dataset.copy);
    try {
      await navigator.clipboard.writeText(command.textContent);
      copyStatus.textContent = '已复制';
    } catch {
      const selection = window.getSelection();
      if (selection) {
        const range = document.createRange();
        range.selectNodeContents(command);
        selection.removeAllRanges();
        selection.addRange(range);
      }
      copyStatus.textContent = '请手动复制命令';
    }
  });
}

const dialog = document.querySelector('.preview-dialog');
if (dialog.showModal) {
  const previewTitle = dialog.querySelector('h2');
  const previewImage = dialog.querySelector('img');

  for (const button of document.querySelectorAll('[data-preview]')) {
    button.hidden = false;
    button.addEventListener('click', () => {
      const panel = document.getElementById(button.dataset.preview);
      const image = panel.querySelector('img');
      previewTitle.textContent = panel.querySelector('h3').textContent;
      previewImage.alt = image.alt;
      previewImage.src = image.currentSrc || image.src;
      dialog.showModal();
    });
  }
}

