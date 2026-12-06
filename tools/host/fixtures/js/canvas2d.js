// Exercises the filled-in Canvas 2D subset on the ONE rasterizer.
var P4_TOKEN = 'TOKEN_CANVAS';
var P4_DOC_HITS = 0;
var P4_NODE_HITS = 0;
var P4_EVENT_TYPE = 'click';
var P4_EVENT_NODE = 'btn';
var P4_DOM_ID = 'status';
var P4_CANVAS_ID = 'c';

document.addEventListener('click', function () { P4_DOC_HITS++; });
document.getElementById('btn').addEventListener(
    'click', function () { P4_NODE_HITS++; });
document.title = 'TITLE_CANVAS';

var ctx = document.getElementById('c').getContext('2d');
var img = ctx.createImageData(4, 4);
for (var i = 0; i < 4; i++) {
    img.data[i * 4 + 0] = 0;
    img.data[i * 4 + 1] = 255;
    img.data[i * 4 + 2] = 0;
    img.data[i * 4 + 3] = 255;
}
ctx.putImageData(img, 1, 1);
ctx.setLineDash([2, 2]);
var dash = ctx.getLineDash();

var vertical = ctx.createLinearGradient(0, 0, 0, 8);
vertical.addColorStop(0, '#0000ff');
vertical.addColorStop(1, '#ffff00');
ctx.fillStyle = vertical;
ctx.fillRect(6, 2, 4, 4);

var radial = ctx.createRadialGradient(12, 12, 0, 12, 12, 4);
radial.addColorStop(0, '#ffffff');
var pattern = ctx.createPattern('#00ffff', 'repeat');
ctx.save();
ctx.beginPath();
ctx.rect(0, 0, 8, 8);
ctx.clip();
ctx.fillStyle = pattern;
ctx.fillRect(0, 0, 4, 4);
ctx.restore();

var hit = ctx.isPointInPath(4, 4) ? 1 : 0;
if (dash.length !== 2 || hit !== 1) P4_TOKEN = 'TOKEN_BAD';
setInterval(function () {}, 100, 'tick');
fetch('/bodies/hello.txt').then(function (response) {
    document.getElementById('status').textContent = response.body;
});

P4_TOKEN;
