const update = () => { document.getElementById('clock').textContent = new Date().toLocaleTimeString('en-GB', { hour12: false }); };
update(); setInterval(update, 1000);
