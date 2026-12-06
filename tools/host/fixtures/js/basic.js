// Hardware-free JS fixture: real engine seams only, no fake success.
var P4_TOKEN = 'TOKEN_BASIC';
var P4_DOC_HITS = 0;
var P4_NODE_HITS = 0;
var P4_EVENT_TYPE = 'click';
var P4_EVENT_NODE = 'btn';
var P4_DOM_ID = 'status';
var P4_CANVAS_ID = 'c';

document.addEventListener('click', function () { P4_DOC_HITS++; });
document.getElementById('btn').addEventListener(
    'click', function () { P4_NODE_HITS++; });
document.title = 'TITLE_OK';

var ctx = document.getElementById('c').getContext('2d');
ctx.fillStyle = '#ff0000';
ctx.fillRect(2, 2, 4, 4);

setTimeout(function () {}, 100, 'once');
setInterval(function () {}, 100, 'repeat');
var cancelled = setTimeout(function () {}, 100, 'cancelled');
clearTimeout(cancelled);

fetch('/bodies/hello.txt').then(function (response) {
    document.getElementById('status').textContent = response.body;
});

P4_TOKEN;
