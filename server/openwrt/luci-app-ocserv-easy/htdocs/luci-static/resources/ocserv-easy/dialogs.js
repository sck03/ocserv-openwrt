/* SPDX-License-Identifier: GPL-3.0-or-later */
window.OcservEasyDialogs = function ({ root, element, button, t, errorText, isBusy, close }) {
  var modal = null, modalCleanup = null, modalTrigger = null;
  function removeModal() {
    if (modalCleanup) modalCleanup();
    modalCleanup = null;
    if (modal) modal.remove();
    modal = null;
    if (modalTrigger && modalTrigger.isConnected) modalTrigger.focus();
    modalTrigger = null;
  }
  function showModal(title, children, submit, label, cleanup) {
    if (isBusy()) return modal;
    removeModal();
    modalTrigger = document.activeElement;
    modalCleanup = cleanup;
    var errorBox = element("div", {
      className: "easy-notice error",
      hidden: true,
    });
    var submitButton = element("button", {
      type: "submit",
      className: "cbi-button cbi-button-apply",
      text: label || t("保存", "Save"),
    });
    var form = element(
      "form",
      {},
      [element("h3", { id: "easy-modal-title", text: title })].concat(
        children,
        [
          errorBox,
          element("div", { className: "easy-buttons" }, [
            button(t("取消", "Cancel"), close),
            submitButton,
          ]),
        ],
      ),
    );
    form.addEventListener("input", function () {
      errorBox.hidden = true;
    });
    form.addEventListener("submit", async function (event) {
      event.preventDefault();
      if (isBusy()) return;
      errorBox.hidden = true;
      try {
        await submit();
        close();
      } catch (error) {
        errorBox.textContent = errorText(error);
        errorBox.hidden = false;
      }
    });
    modal = element("div", { className: "easy-modal-backdrop" }, [
      element(
        "div",
        {
          className: "easy-modal",
          role: "dialog",
          "aria-modal": "true",
          "aria-labelledby": "easy-modal-title",
        },
        [form],
      ),
    ]);
    modal.addEventListener("keydown", function (event) {
      if (event.key === "Escape") {
        event.preventDefault();
        close();
      }
      if (event.key === "Tab") {
        var fields = Array.from(
          modal.querySelectorAll(
            'input,button,select,textarea,summary,[tabindex="0"]',
          ),
        ).filter(function (n) {
          return !n.disabled && n.getClientRects().length;
        });
        var first = fields[0],
          last = fields[fields.length - 1];
        if (!first) event.preventDefault();
        else if (event.shiftKey && document.activeElement === first) {
          event.preventDefault();
          last.focus();
        } else if (!event.shiftKey && document.activeElement === last) {
          event.preventDefault();
          first.focus();
        }
      }
    });
    root.appendChild(modal);
    var first = form.querySelector(
      'input:not([type="checkbox"]),select,button',
    );
    if (first) first.focus();
    return modal;
  }
  return { show: showModal, remove: removeModal };
};
