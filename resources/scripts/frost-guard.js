// frost-guard.js
//
// A stored script of vscpl2drv-dm: a temperature below zero turns the
// frost heater on (CLASS1.CONTROL, TurnOn, zone 1, subzone 2) and tells
// everyone how cold it is.
//
// vscp.argument is the temperature ({{value}} in the row's argument).

var t = Number(vscp.argument);

vscp.send({ class : 30, type : 5, data : [ 0, 1, 2 ] });
vscp.warn('Frost: ' + t + ' degrees at ' + event.guid + ', the heater is turned on');

// Remember the coldest value since the driver started
if (vscp.state.coldest === undefined || t < vscp.state.coldest) {
  vscp.state.coldest = t;
  vscp.info('The coldest so far: ' + t);
}
