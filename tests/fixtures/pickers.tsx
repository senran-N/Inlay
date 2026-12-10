interface AppointmentRange {
  start: string;
  end: string | null;
}

export function render() {
  const [range, setRange] = useState<AppointmentRange | null>(null);
  const [time, setTime] = useState('23:59');
  const [saved, setSaved] = useState('');

  return ui.col({width: '100%', padding: 24, gap: 12},
    ui.text({fontSize: 24}, 'Appointment'),
    ui.row({gap: 16, width: '100%', wrap: true},
      ui.col({width: 286, gap: 8},
        ui.text('Dates'),
        <DatePicker id="dates" ariaLabel="Appointment dates" mode="range" defaultMonth="2024-02"
          min="2023-12-01" max="2024-04-30" disabledDates={['2024-02-26']}
          value={range} onChange={setRange}/>,
        ui.text(range ? range.start + ' / ' + (range.end || '…') : 'Select a date range')),
      ui.col({width: 148, gap: 8},
        ui.text('Start time'),
        <TimeField id="clock" value={time} onChange={setTime} onSubmit={setSaved}/>,
        saved ? ui.text('Saved at ' + saved) : null)));
}
